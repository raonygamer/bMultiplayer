#include <multiplayer/campaign/Combat.hpp>
#include <multiplayer/campaign/Injuries.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/CombatFrames.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        using bjit::guest::Register;
        using foundry::game::CodeSite;

        /// Player's bullet virtual. The last argument is unused but belongs to the callee's stack.
        using PlayerBullet = foundry::GFunction<void(foundry::InRegister<Register::ECX, GPointer<Character>>, std::uint32_t, GPointer<const Vector4>, float, std::uint32_t, std::int32_t, GPointer<Character>, std::uint32_t)>;
        constexpr CodeSite BulletEntry = { { 0x001ED990 }, "55 8B EC 83 E4 F0 83 EC 24 53 8B D9 8B 83 84 03 00 00" };
        /// The victim is alive. A guest may present only a private server receipt.
        constexpr CodeSite Protection = { { 0x001ED9AC }, "8A 83 F2 08 00 00 84 C0 74 13 8B 45 1C 6A 03" };
        /// The shooter is live in ESI. Friendly rounds have no enemy burst decision.
        constexpr CodeSite CheckBurst = { { 0x001ED9CC }, "8B 86 78 03 00 00 83 F8 FF 74 12 6A 01 50 A1" };
        /// Past the native blank check and before the HUD, vibration and health paths.
        constexpr CodeSite ApplyHit = { { 0x001EDA02 }, "8D 86 A0 00 00 00 8B 08 8B 50 04 89 4C 24 20" };
        /// EAX points to the attacker's origin. No shooter needs to survive on a replica.
        constexpr CodeSite Indicate = { { 0x001EDA08 }, "8B 08 8B 50 04 89 4C 24 20 8B 48 08 F3 0F 10" };
        /// Presentation has completed. Do not debit the local health a second time.
        constexpr CodeSite Subtract = { { 0x001EDA76 }, "F3 0F 10 83 F0 02 00 00 F3 0F 5C 45 10 0F 57 C9" };
        /// Directional camera reaction, using the direction passed to the player handler.
        constexpr CodeSite Kick = { { 0x001EDB2E }, "8B 0D ? ? ? ? F3 0F 10 41 20 F3 0F 11 44 24 18" };
        /// Common return without touching any player-only effects or a death controller.
        constexpr CodeSite Done = { { 0x001EDBAE }, "5F 5E 5B 8B E5 5D C2 1C 00" };

        /// @tparam T Synchronous hit context owned by the invoking frame.
        template <typename T>
        struct Scope
        {
            T*& Current; ///< Storage read by hooks in the nested title call.
            T* Previous; ///< Previous value even when the title unwinds.

            /// Restore the enclosing handler.
            ~Scope()
            {
                Current = Previous;
            }
        };
    }

    Injuries::~Injuries()
    {
        if (reaction)
            foundry::GAllocator::Free(reaction);
    }

    bool Injuries::InstallHits(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { BulletEntry, Protection, CheckBurst, ApplyHit, Indicate, Subtract, Kick, Done };
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "player wounds", Sites))
            return false;
        hooks.HookInstruction(Protection.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (call && call->Origin)
            {
                cpu.GetRegister(Register::EAX) = call->Origin;
                cpu.ContinueAt(Indicate.Address);
            }
            else if (actors.IsFollowing())
                cpu.ContinueAt(Done.Address);
        });
        hooks.HookInstruction(CheckBurst.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            const auto source = combat.GetShooter();
            if (source == Unassigned || !actors.FriendlyFire())
                return;
            if (auto* partner = actors.Partner(source))
            {
                auto& hit = GPointer<PlayerHitFrame>(cpu.GetRegister(Register::EBP))->Hit;
                hit.Shooter = GPointer<Character>::Of(partner);
                cpu.GetRegister(Register::ESI) = hit.Shooter.GetAddress();
                cpu.ContinueAt(ApplyHit.Address);
            }
        });
        hooks.HookInstruction(ApplyHit.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            auto& hit = GPointer<PlayerHitFrame>(cpu.GetRegister(Register::EBP))->Hit;
            if (combat.GetShooter() == Unassigned && hit.Shooter && Actors::IsEnemy(*hit.Shooter))
                hit.Damage *= actors.EnemyDamage();
            if (call && call->Player && cpu.GetRegister(Register::EBX) == call->Player)
            {
                call->Power = hit.Damage;
                cpu.ContinueAt(Done.Address);
            }
        });
        hooks.HookInstruction(Subtract.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (call && call->Origin)
                cpu.ContinueAt(Kick.Address);
        });
        return true;
    }

    void Injuries::Bullet(std::uint8_t slot, const Character& target, const BulletHit& hit)
    {
        const auto source = combat.GetShooter();
        if (source != Unassigned || hit.Shooter->Type == Character::Player)
        {
            if (!actors.FriendlyFire() || slot == source || (source == Unassigned && network.GetRoom().IsDedicatedServer()))
                return;
            const auto* shooter = source == Unassigned ? hit.Shooter.Get() : actors.Partner(source);
            if (shooter)
                Hurt(slot, hit.Damage, &shooter->Position);
            return;
        }
        if (!Actors::IsEnemy(*hit.Shooter) || !hit.Shooter->Brain)
            return;
        const auto* patient = FindPatient(slot);
        if (!patient)
            return;
        // The visible soldier ends at 0x3C0. Never give the player virtual that
        // address, the local player's health, or the guest's reported health.
        const auto player = treatment.Player(slot, patient->Owner, patient->Points);
        if (!player)
            return;
        player->Position = target.Position;
        HitCall current{ .Player = player.GetAddress() };
        const Scope scope = { call, std::exchange(call, &current) };
        PlayerBullet{ BulletEntry.Address }(player, 0, hit.Direction, hit.Damage, hit.Part, hit.Weapon, hit.Shooter, 0);
        Hurt(slot, current.Power, &hit.Shooter->Position);
    }

    void Injuries::React(const Event& event, Character& player)
    {
        const auto room = network.GetRoom();
        const auto& data = event.Data;
        if (room.Mode != Role::Guest || data[7] != room.Local || protocol::Read<std::uint32_t>(data, 10) != network.GetParticipant(room.Local) ||
            player.LifeState != Character::Alive || !(player.Health > 0) || call)
            return;
        const auto power = protocol::Read<float>(data, 14);
        const auto point = protocol::Read<Vector3>(data, 18);
        if (!(power > 0 && std::isfinite(power)) || !std::ranges::all_of(point, [](float v)
        {
            return std::abs(v) < 32768.f;
        }))
            return;
        constexpr std::uint32_t Mask = 15;
        if (!reaction)
            reaction = foundry::GAllocator::Allocate(2 * sizeof(Vector4) + Mask);
        if (!reaction)
            return;
        const GPointer<Vector4> vectors((reaction.GetAddress() + Mask) & ~Mask);
        vectors[0] = { point[0], point[1], point[2], 0.f };
        const float x = player.Position[0] - point[0];
        const float y = player.Position[1] - point[1];
        const float z = player.Position[2] - point[2];
        const float length = std::max(.001f, std::hypot(x, y, z));
        vectors[1] = { x / length, y / length, z / length, 0.f };
        HitCall current{ .Origin = vectors.GetAddress() };
        const Scope scope = { call, std::exchange(call, &current) };
        PlayerBullet{ BulletEntry.Address }(GPointer<Character>::Of(&player), 0, GPointer<const Vector4>::Of(&vectors[1]), power, 0, 0, nullptr, 0);
    }
}
