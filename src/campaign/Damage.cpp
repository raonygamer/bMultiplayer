#include <multiplayer/campaign/ArmPose.hpp>
#include <multiplayer/campaign/Combat.hpp>
#include <multiplayer/campaign/Damage.hpp>
#include <multiplayer/campaign/Injuries.hpp>
#include <multiplayer/campaign/Melee.hpp>
#include <multiplayer/campaign/Projectiles.hpp>
#include <multiplayer/campaign/Scorecard.hpp>
#include <multiplayer/protocol/Control.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/CombatFrames.hpp>
#include <foundry/black/UnitProp.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace multiplayer::campaign
{
    using namespace black;
    using protocol::Read;
    using protocol::Write;

    namespace
    {
        using bjit::guest::Register;
        /// The ground probe found more than two metres below ESI. BLACK kills
        /// AI here unless their model is 29..31 (0x181380), before landing.
        constexpr foundry::game::CodeSite FatalDrop = { { 0x001DF7DC }, "8B 54 24 0C 0F 57 C0 A1 ? ? ? ? 52 8B CE F3 0F 11 86 F0 02 00 00 E8 ? ? ? ? EB 0D" };
        /// Resume the same ground contact update as the player and allied models.
        constexpr foundry::game::CodeSite GroundContact = { { 0x001DF807 }, "8A 86 A0 03 00 00 84 C0 74 0A 8B 44 24 54 89 86 60 03 00 00" };

        /// A falling heavy object or a crushing impact qualified at 0x1D5B70.
        constexpr foundry::game::CodeSite FatalImpact = { { 0x001ED7B8 }, "8B 55 10 0F 57 C0 8B 8F 24 03 00 00 6A 00 52 8B 55 08 52" };
        /// XMM0 holds the capped damage before BLACK subtracts it from the player's health.
        constexpr foundry::game::CodeSite ImpactPower = { { 0x001ED8FC }, "F3 0F 10 44 24 18 F3 0F 5C 44 24 0C 0F 2F C8 72 21" };
        /// Both paths return here after feedback on the local player controller.
        constexpr foundry::game::CodeSite ImpactEnd = { { 0x001ED980 }, "5F 5E 8B E5 5D C2 10 00" };

        /// Player strike dispatches to Character::Strike at 0x1ED6C4, with native hit feedback.
        constexpr foundry::game::CodeSite PlayerStrike = { { 0x001ED5D0 }, "55 8B EC 83 E4 F0 83 EC 24 8B 45 14 05 A0 00 00 00" };
        /// Group zero normally rejects a strike before computing its damage.
        constexpr foundry::game::CodeSite StrikeTeam = { { 0x001DFAA4 }, "85 C0 0F 84 ? ? ? ? 8B 45 0C 0F 28 08 0F 28 87 F0 00 00 00" };
        /// All melee branches join here with the actual power, replacing the caller's hint.
        constexpr foundry::game::CodeSite StrikePower = { { 0x001DFB52 }, "F3 0F 11 45 10 75 14 F3 0F 10 8F F0 02 00 00 F3 0F 5C C8" };
        /// Return without applying the computed hit to the borrowed squad body.
        constexpr foundry::game::CodeSite StrikeEnd = { { 0x001DFC21 }, "5F 5E 5B 8B E5 5D C2 10 00" };

        /// The player handler has issued rumble, directional feedback and pain effects.
        constexpr foundry::game::CodeSite BlastPower = { { 0x001ED56C }, "F3 0F 10 4D 10 F3 0F 59 0D ? ? ? ? F3 0F 10 86 F0 02 00 00 F3 0F 5C C1" };
        /// Leave the player's health to the server confirmation.
        constexpr foundry::game::CodeSite BlastEnd = { { 0x001ED5BA }, "5F 5E 5B 8B E5 5D C2 1C 00" };

        /// @param requested Hit sound class sent by the host.
        /// @return A noise mapped to a loaded weapon, or zero before the armoury is ready.
        unsigned SelectNoise(unsigned requested)
        {
            const auto* database = WeaponDatabase::Get();
            const auto usable = [database](unsigned id)
            {
                if (id == 0 || id > 18 || !database)
                    return false;
                const auto type = WeaponDatabase::NoiseWeapons[id];
                return type >= 0 && database->Definition(type);
            };
            if (usable(requested))
                return requested;
            const auto types = *WeaponDatabase::NoiseClasses;
            const auto fallback = types ? types[0] : 0;
            return usable(fallback) ? fallback : 0;
        }
    }

    Damage::Damage(API& service, Actors& characters, Events& channel, const Combat& replay, const Projectiles& explosives, Injuries& patients, Scorecard& ledger) :
        network(service),
        actors(characters),
        events(channel),
        shots(replay),
        projectiles(explosives),
        injuries(patients),
        scores(ledger)
    {
    }

    Damage::~Damage()
    {
        foundry::GAllocator::Free(allocation);
    }

    std::uint8_t Damage::GetAttacker() const noexcept
    {
        return source != Unassigned ? source : shots.GetShooter();
    }

    void Damage::ResolveImpact(bjit::hook::InstructionContext& cpu, float power)
    {
        const GPointer<const Character> body(cpu.GetRegister(Register::EDI));
        if (!body)
            return;
        if (actors.IsRemote(*body) && IsPartner(body->Object.Key))
            injuries.Hurt(PartnerSlot(body->Object.Key), power);
        else if (!actors.IsFollowing())
            return;
        // Neither the AI controller on a partner nor the guest's predicted
        // collision owns a player health transition or native death callback.
        cpu.ContinueAt(ImpactEnd.Address);
    }

    template <typename Hit>
    void Damage::Impact(foundry::GPointer<black::Character> body, Hit hit, const black::Vector4* origin, float power, unsigned side)
    {
        if (body && actors.IsRemote(*body))
            return;
        const auto room = network.GetRoom();
        if (!body || room.Mode != Role::Host || body->Type == Character::Player || !body->Brain || body->LifeState != Character::Alive || body->Object.Key == Identity{})
            return hit();

        // The blast and physics death paths can clear the script key before
        // returning. Save the identity first, then publish only actual deaths.
        const auto key = body->Object.Key;
        const bool enemy = Actors::IsEnemy(*body);
        Vector4 direction = { 0, 0, 1, 0 };
        if (origin)
            for (unsigned i = 0; i < 3; ++i)
                direction[i] = body->Position[i] - (*origin)[i];
        // An object launched by the blast can hit before the victim receives
        // the queued shock wave. BLACK records the collision immediately
        // (0x1DFD25, 0x1D605F) and clears the victim's key before the blast.
        constexpr std::uint8_t Collision = 2;
        constexpr std::uint8_t Explosion = 4;
        const bool allied = side == ProjectilePool::Ally && (!origin || origin == &body->Explosion.Origin);
        const auto owner = allied ? projectiles.GetThrower(*body) : Unassigned;
        const auto attacker = std::exchange(source, owner);
        const auto flag = origin ? Explosion : Collision;
        const auto category = std::exchange(kind, owner == Unassigned ? 0 : flag);
        const auto previous = std::exchange(pending, key);
        hit();
        const bool reported = std::exchange(pending, previous) != key;
        if (!reported && (body->LifeState != Character::Alive || body->Health <= 0))
        {
            auto* world = World::Get();
            Send(enemy, side == ProjectilePool::Player && world ? &world->Local : nullptr, key, 0, 0, direction, power);
        }
        kind = category;
        source = attacker;
    }

    bool Damage::Install(foundry::HookGroup& hooks)
    {
        if (!Character::Die || !Character::DeathManager || !WeaponDatabase::Current || !WeaponDatabase::NoiseWeapons || !WeaponDatabase::NoiseClasses || !MissionScore::RecordKill ||
            !WeaponInstance::Melee || !Character::Strike || !Character::Blast || !Character::Crush || !Character::Impact || !Character::PlayerImpact)
            return false;
        constexpr std::array Sites = { PlayerStrike, StrikeTeam, StrikePower, StrikeEnd, BlastPower, BlastEnd, FatalDrop, GroundContact, FatalImpact, ImpactPower, ImpactEnd };
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "campaign damage", Sites))
            return false;
        hooks.HookInstruction(StrikeTeam.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            const GPointer<const Character> body(cpu.GetRegister(Register::EDI));
            if (body && ((source != Unassigned && actors.FriendlyFire() && body->Type == Character::Player) ||
                         (IsPartner(body->Object.Key) && network.GetRoom().Mode == Role::Host)))
                cpu.GetRegister(Register::EAX) = 1;
        });
        hooks.HookInstruction(StrikePower.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            const GPointer<const Character> victim(cpu.GetRegister(Register::EDI));
            if (!victim)
                return;
            const bool player = victim->Type == Character::Player;
            const auto slot = PartnerSlot(victim->Object.Key);
            if (!player && slot == Unassigned)
                return;
            const auto attacker = GPointer<const StrikeFrame>(cpu.GetRegister(Register::EBP))->Attacker;
            const bool hostile = attacker && Actors::IsEnemy(*attacker);
            auto& power = cpu.GetXMM(0).F32[0];
            if (hostile)
                power *= actors.EnemyDamage();
            if (!player)
            {
                injuries.Hurt(slot, power, attacker ? &attacker->Position : nullptr);
                cpu.ContinueAt(StrikeEnd.Address);
            }
            else if (actors.IsFollowing() && (hostile || source != Unassigned))
                power = 0;
        });
        hooks.HookFunction(MissionScore::RecordKill, [this](auto& original, GPointer<MissionScore> score)
        {
            // Both 0x1E7963 and 0x1DFB85 count the player's group. A partner
            // belongs to that group, but only their machine should score the kill.
            if (!score || GetAttacker() == Unassigned)
                return original(score);
            // BLACK derives movement and streak flags (bits 8+) on the scorer.
            kind |= static_cast<std::uint8_t>(score->KillFlags);
            score->KillFlags = 0;
        });
        hooks.HookFunction(WeaponInstance::Melee, [this](auto& original, GPointer<WeaponInstance> weapon)
        {
            // The animation marker fires for misses as well. The authority chooses
            // the victim without a name, damage amount or ray from the caller.
            if (weapon && network.GetRoom().Mode == Role::Guest)
                if (const auto* world = World::Get(); world && weapon->Owner.Get() == &world->Local)
                    network.RequestAction(protocol::Action::Strike);
            original(weapon);
        });
        hooks.HookFunction(Character::Strike, [this](auto& original, GPointer<Character> body, unsigned first, GPointer<const Vector4> direction, unsigned third, GPointer<Character> attacker)
        {
            if (!body || !actors.IsRemote(*body))
                return original(body, first, direction, third, attacker);
            const auto* world = World::Get();
            if (!direction || !world || !attacker || body->Object.Key == Identity{})
                return;
            if (IsPartner(body->Object.Key) && network.GetRoom().Mode == Role::Host)
            {
                // Let BLACK choose the damage from the attack angle and equipment.
                // The strike power hook debits the guest instead of the squad proxy.
                const bool local = attacker.Get() == &world->Local && !network.GetRoom().IsDedicatedServer();
                if (Actors::IsEnemy(*attacker) || (actors.FriendlyFire() && (local || source != Unassigned)))
                    original(body, first, direction, third, attacker);
            }
        });
        hooks.HookInstruction(BlastPower.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (actors.IsFollowing())
                cpu.ContinueAt(BlastEnd.Address);
        });
        hooks.HookFunction(Character::Blast, [this](auto& original, GPointer<Character> body, unsigned first, unsigned second, float power, GPointer<const Vector4> origin, unsigned fifth, unsigned side, unsigned last)
        {
            if (body && actors.IsRemote(*body) && IsPartner(body->Object.Key))
            {
                // The delayed shock wave now includes simultaneous contributions.
                // The player handler multiplies the total by 0.8 at 0x1ED571.
                injuries.Hurt(PartnerSlot(body->Object.Key), power * .8f, origin.Get());
                return;
            }
            Impact(body, [&]
            {
                original(body, first, second, power, origin, fifth, side, last);
            }, origin.Get(), power, side);
        });
        hooks.HookInstruction(FatalDrop.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            // A partner may wear an enemy model. Only the server can retire
            // its players or decide which mission actors died in a fall.
            const GPointer<const Character> body(cpu.GetRegister(Register::ESI));
            if (body && actors.IsRemote(*body))
                cpu.ContinueAt(GroundContact.Address);
        });
        hooks.HookInstruction(FatalImpact.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            ResolveImpact(cpu, 1200.f);
        });
        hooks.HookInstruction(ImpactPower.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            ResolveImpact(cpu, cpu.GetXMM(0).F32[0]);
        });
        hooks.HookFunction(Character::Impact, [this](auto& original, GPointer<Character> body, unsigned first, unsigned second, float impulse, GPointer<void> object)
        {
            if (body && actors.IsRemote(*body) && IsPartner(body->Object.Key))
            {
                // Use BLACK's player volume, speed and direction tests on this
                // character. Both successful branches exit before player feedback.
                if (object && network.GetRoom().Mode == Role::Host)
                    Character::PlayerImpact(body, first, second, impulse, object);
                return;
            }
            Impact(body, [&]
            {
                original(body, first, second, impulse, object);
            }, nullptr, impulse, object ? object.As<UnitProp>()->ImpactSide : 0);
        });
        hooks.HookFunction(Character::Crush, [this](auto& original, GPointer<Character> body, GPointer<void> object, float impulse)
        {
            // Character-on-character crush at 0x1D601F is AI-only and
            // expressly excludes all three squad types at 0x1D6028.
            Impact(body, [&]
            {
                original(body, object, impulse);
            }, nullptr, impulse, object ? object.As<Character>()->ImpactSide : 0);
        });
        hooks.HookFunction(Character::Die, [this](auto& original, std::uint32_t noise, GPointer<void> manager, GPointer<Character> victim, std::uint32_t part, GPointer<const Vector4> direction, float damage, GPointer<Character> shooter)
        {
            if (!applying && victim && victim->Brain && victim->Type != Character::Player && victim->Object.Key != Identity{})
            {
                const auto room = network.GetRoom();
                if (room.Mode == Role::Host && !IsPartner(victim->Object.Key))
                    Send(Actors::IsEnemy(*victim), shooter.Get(), victim->Object.Key, noise, part, direction ? *direction : Vector4{ 0, 0, 1, 0 }, damage);
                else if (actors.IsFollowing() && !IsPartner(victim->Object.Key))
                {
                    victim->Health = std::max(1.f, victim->Health);
                    return;
                }
            }
            original(noise, manager, victim, part, direction, damage, shooter);
        });
        return true;
    }

    void Damage::Send(bool enemy, Character* shooter, Identity key, unsigned noise, unsigned part, const Vector4& direction, float damage)
    {
        const auto* host = network.GetSample(0);
        if (!host || !host->Ready)
            return;
        if (pending == key)
            pending = {};
        Event event(Operation::Death);
        event.Data[7] = static_cast<std::uint8_t>(part);
        event.Data[9] = GetAttacker();
        if (event.Data[9] == Unassigned)
        {
            auto* world = World::Get();
            if (world && shooter == &world->Local)
                event.Data[9] = 0;
            for (std::uint8_t slot = 1; shooter && slot < Capacity; ++slot)
                if (actors.Partner(slot) == shooter)
                    event.Data[9] = slot;
        }
        else
            event.Data[19] = std::exchange(kind, 0);
        if (enemy && event.Data[9] < Capacity)
            scores.Kill(event.Data[9]);
        if (!network.GetRoom().Guests())
            return;
        Write(event.Data, 10, key);
        event.Data[20] = Event::Hit;
        event.SetGeneration(actors.ConfirmDeath(key));
        event.Data[21] = static_cast<std::uint8_t>(noise);
        Write(event.Data, 22, Vector4{ direction[0], direction[1], direction[2], 0 });
        Write(event.Data, 38, damage);
        events.Post(event);
        foundry::Logger::Debug("multiplayer: kill {:x} {:x} part {} noise {}", key[0], key[1], part, noise);
    }

    bool Damage::Direction(const Vector4& vector)
    {
        if (!ray)
        {
            allocation = foundry::GAllocator::Allocate(31);
            if (!allocation)
                return false;
            ray = GPointer<Vector4>((allocation.GetAddress() + 15) & ~15u);
        }
        const auto length = std::hypot(vector[0], vector[1], vector[2]);
        if (!(length < 4096))
            return false;
        if (length > .01f)
            *ray = { vector[0] / length, vector[1] / length, vector[2] / length, 0 };
        else
            *ray = { 0, 0, 1, 0 };
        return true;
    }

    void Damage::Strike(std::uint8_t slot, World& world, Armory& supplies, Sightline& sight)
    {
        const auto* player = network.GetPlayer(slot);
        protocol::Controls pad;
        if (!player || !player->Playing || !player->Weapon || !actors.Simulated(slot) || !supplies.Ready(slot) ||
            !network.TakeAction(slot, protocol::Action::Strike, &pad))
            return;
        auto* attacker = actors.Partner(slot);
        if (!attacker || !supplies.Use(slot, protocol::Action::Strike, player->Weapon - 1u))
            return;
        const auto forward = Joint::View(pad.Yaw, pad.Pitch).Forward;
        auto* target = Melee::Select(world, sight, actors, network, slot, player->View[3], forward);
        if (!target || !Direction({ forward[0], forward[1], forward[2], 0 }))
            return;
        const auto previous = std::exchange(source, slot);
        const auto category = std::exchange(kind, 0);
        if (target == &world.Local)
        {
            using StrikePlayer = foundry::GFunction<void(foundry::InRegister<Register::ECX, GPointer<Character>>, unsigned, GPointer<const Vector4>, float, GPointer<Character>)>;
            const StrikePlayer strike(PlayerStrike.Address);
            strike(GPointer<Character>::Of(target), 0, ray, 60.f, GPointer<Character>::Of(attacker));
        }
        else
            Character::Strike(GPointer<Character>::Of(target), 0, ray, std::bit_cast<std::uint32_t>(60.f), GPointer<Character>::Of(attacker));
        source = previous;
        kind = category;
    }

    void Damage::Apply(const Event& event, World& world)
    {
        const auto& record = event.Data;
        const auto key = Read<Identity>(record, 10);
        const auto damage = Read<float>(record, 38);
        if (key == Identity{} || IsPartner(key) || !std::isfinite(damage) || !Direction(Read<Vector4>(record, 22)))
            return;
        // Deaths are ordered and delivered once. Score the host's decision
        // even if the unreliable pose stream has already replaced the actor.
        const bool credited = (record[20] & Event::Credit) && record[9] == network.GetRoom().Local;
        if (auto score = *MissionScore::Current; credited && score && score->Values)
        {
            const auto flags = score->KillFlags;
            score->KillFlags = (record[20] & Event::Stamped) ? record[19] : 0;
            MissionScore::RecordKill(score);
            score->KillFlags = flags;
        }
        if (!actors.Retire(key, event.GetGeneration()) || !*Character::DeathManager)
            return;
        auto* body = Actors::Find(key);
        if (!body || body->LifeState != Character::Alive)
            return;
        const auto power = std::clamp(damage, 1.f, 10000.f);
        const auto noise = SelectNoise((record[20] & Event::Hit) ? record[21] : 0);
        if (!noise)
            return;
        const auto part = record[7] < 16 ? record[7] : 0;
        applying = true;
        body->Health = 0;
        auto* shooter = credited ? &world.Local : actors.Partner(record[9]);
        // The native routine measures the attacker's distance unconditionally
        // (0x205DA3). Environmental deaths and departed peers have no local actor.
        Character::Die(noise, *Character::DeathManager, GPointer<Character>::Of(body), part, ray, power, GPointer<Character>::Of(shooter ? shooter : &world.Local));
        applying = false;
        foundry::Logger::Debug("multiplayer: applied death {:x} {:x}", key[0], key[1]);
    }

}
