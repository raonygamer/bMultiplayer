#include <multiplayer/campaign/Combat.hpp>
#include <multiplayer/campaign/Injuries.hpp>
#include <multiplayer/campaign/RoomSettings.hpp>

#include <foundry/Runner.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <bit>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;
    using bjit::guest::Register;

    namespace
    {
        using foundry::game::CodeSite;

        /// EAX is the target's brain. Squad types override the range-dependent blank chance with one.
        constexpr CodeSite SquadTarget = { { 0x00189E9E }, "83 B8 90 00 00 00 01 75 1A 8B 80 A8 0C 00 00 83 F8 1D 74 0A 83 F8 1E 74 05 83 F8 1F 75 05 F3 0F 11 46 6C" };
        /// Continue with the shooter's own constraints and BLACK's normal random roll.
        constexpr CodeSite ShooterType = { { 0x00189EC1 }, "8B 81 A8 0C 00 00 83 F8 1D 74 0A 83 F8 1E 74 05" };
    }

    Injuries::Injuries(API& service, Armory& supplies, Actors& characters, const Combat& shots, Events& channel, const RoomSettings& rules) noexcept :
        network(service),
        armory(supplies),
        actors(characters),
        combat(shots),
        events(channel),
        settings(rules)
    {
    }

    bool Injuries::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { SquadTarget, ShooterType };
        if (!Character::TakeDamage || !LookController::Message || !treatment.Install(hooks) || !InstallHits(hooks) ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "squad live fire", Sites))
            return false;
        hooks.HookInstruction(SquadTarget.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (!server)
                return;
            const auto target = GPointer<const AIBrain>(cpu.GetRegister(Register::EAX));
            if (target && target->Body && IsPartner(target->Body->Object.Key))
                cpu.ContinueAt(ShooterType.Address);
        });
        hooks.HookFunction(Character::TakeDamage, [this](auto& original, GPointer<Character> target, std::uint32_t first, std::uint32_t second, float power, std::uint32_t fourth, std::uint32_t fifth, GPointer<Character> shooter, std::uint32_t last)
        {
            if (target && actors.IsRemote(*target))
            {
                const auto slot = PartnerSlot(target->Object.Key);
                if (slot == Unassigned)
                    target->Hit = 1;
                else if (server && shooter)
                {
                    BulletHit hit{};
                    hit.Direction = GPointer<const Vector4>(second);
                    hit.Damage = power;
                    hit.Part = fourth;
                    hit.Weapon = std::bit_cast<std::int32_t>(fifth);
                    hit.Shooter = shooter;
                    Bullet(slot, *target, hit);
                }
                return 0u;
            }
            if (target && combat.GetShooter() != Unassigned)
            {
                if (target->Type == Character::Player)
                    return 0u;
                if (auto* body = actors.Partner(combat.GetShooter()))
                    shooter = GPointer<Character>::Of(body);
            }
            return original(target, first, second, power, fourth, fifth, shooter, last);
        });
        hooks.HookFunction(Character::UseHealthPack, [this](auto& original, GPointer<Character> body, unsigned mode)
        {
            const auto before = body ? body->HealthPacks : 0;
            original(body, mode);
            if (mode != Character::CarriedPack || !body || body->HealthPacks >= before || network.GetRoom().Mode != Role::Guest)
                return;
            const auto* world = World::Get();
            if (world && body.Get() == &world->Local)
                network.RequestAction(protocol::Action::Treat);
        });
        return true;
    }

    void Injuries::Hurt(std::uint8_t slot, float power, const black::Vector4* origin)
    {
        if (!server || !slot || slot >= Capacity || server != network.GetParticipant(0))
            return;
        const auto* player = network.GetPlayer(slot);
        const auto member = network.GetMember(slot);
        if (!player || player->Down || !player->Ready || player->Joining || !member.ID || member.Index >= patients.size())
            return;
        auto& victim = patients[member.Index];
        if (victim.Owner != member.ID || victim.Connection != network.GetParticipant(slot))
            return;
        if (!victim.Points.Hurt(power))
            return;
        network.SetHealth(slot, victim.Points.Remaining());
        if (origin && victim.Points.Remaining() > 0.f)
        {
            // One reaction per tick, including all pellets of a single discharge.
            victim.Power += power;
            std::copy_n(origin->begin(), 3, victim.Origin.begin());
        }
    }

    void Injuries::Update(const Player& local)
    {
        const auto authority = network.GetRoom().Mode == Role::Host ? network.GetParticipant(0) : 0;
        if (authority != server || local.Load != load)
        {
            server = authority;
            load = local.Load;
            patients = {};
        }
        if (!server || !local.Ready)
            return;
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            const auto member = network.GetMember(slot);
            const auto* peer = network.GetPlayer(slot);
            if (!member.ID || member.Index >= patients.size() || !peer || !peer->Ready || peer->Joining || peer->Level != local.Level || !network.GetPlacement(slot))
                continue;
            auto& patient = patients[member.Index];
            const auto id = network.GetParticipant(slot);
            if (patient.Owner != member.ID)
                patient = { .Owner = member.ID, .Connection = id };
            else if (patient.Connection != id)
            {
                // Reconnecting does not heal a wound or grant a revival.
                patient.Connection = id;
                patient.Power = 0;
                if (!patient.Points.Remaining())
                    network.SetHealth(slot, 0);
            }
            patient.Points.Observe(member.ID, local.Difficulty, peer->Down, settings.RespawnPercent());
            if (peer->Down || !patient.Points.Remaining())
                patient.Power = 0;
            else if (patient.Power > 0.f)
            {
                Event event(Operation::Wound);
                event.Data[7] = slot;
                protocol::Write(event.Data, 10, id);
                protocol::Write(event.Data, 14, patient.Power);
                protocol::Write(event.Data, 18, patient.Origin);
                if (events.SendTo(slot, event))
                    patient.Power = 0;
            }
            if (network.TakeAction(slot, protocol::Action::Treat))
                treatment.Apply(slot, member.ID, patient.Points, armory, false);
            network.SetHealth(slot, patient.Points.Remaining());
        }
    }

    const Injuries::Patient* Injuries::FindPatient(std::uint8_t slot) const noexcept
    {
        if (!server || !slot || slot >= Capacity || server != network.GetParticipant(0))
            return nullptr;
        const auto member = network.GetMember(slot);
        if (!member.ID || member.Index >= patients.size())
            return nullptr;
        const auto& patient = patients[member.Index];
        if (patient.Owner != member.ID || patient.Connection != network.GetParticipant(slot))
            return nullptr;
        return &patient;
    }

    bool Injuries::Injured(std::uint8_t slot) const noexcept
    {
        const auto* patient = FindPatient(slot);
        return patient && patient->Points.Injured();
    }

    bool Injuries::CanCarryKit(std::uint8_t slot)
    {
        const auto* patient = FindPatient(slot);
        return patient && treatment.CanCarry(slot, patient->Owner, patient->Points, armory);
    }

    bool Injuries::FirstAid(std::uint8_t slot)
    {
        if (!Injured(slot))
            return false;
        const auto member = network.GetMember(slot);
        auto& patient = patients[member.Index];
        if (!treatment.Apply(slot, member.ID, patient.Points, armory, true))
            return false;
        network.SetHealth(slot, patient.Points.Remaining());
        return true;
    }
}
