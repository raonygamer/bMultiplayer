#include <multiplayer/campaign/Combat.hpp>
#include <multiplayer/campaign/Injuries.hpp>

#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;
    using bjit::guest::Register;

    namespace
    {
        using foundry::game::CodeSite;

        /// @param body Living guest whose server health reached zero.
        void Fall(Character& body)
        {
            body.Health = 0;
            foundry::Logger::Info("multiplayer: downed by server fire");
            LookController::Message(GPointer<LookController>::Of(&body.Controls), 5, 0, 0, 0);
        }

        /// EAX is the target's brain. Squad types override the range-dependent blank chance with one.
        constexpr CodeSite SquadTarget = { { 0x00189E9E }, "83 B8 90 00 00 00 01 75 1A 8B 80 A8 0C 00 00 83 F8 1D 74 0A 83 F8 1E 74 05 83 F8 1F 75 05 F3 0F 11 46 6C" };
        /// Continue with the shooter's own constraints and BLACK's normal random roll.
        constexpr CodeSite ShooterType = { { 0x00189EC1 }, "8B 81 A8 0C 00 00 83 F8 1D 74 0A 83 F8 1E 74 05" };
    }

    Injuries::Injuries(API& service, Events& channel, Armory& supplies, Actors& characters, const Combat& shots) noexcept :
        network(service),
        events(channel),
        armory(supplies),
        actors(characters),
        combat(shots)
    {
    }

    bool Injuries::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array sites = { SquadTarget, ShooterType };
        if (!Character::TakeDamage || !Character::UseHealthPack || !LookController::Message ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "squad live fire", sites))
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
                    Bullet(slot, *shooter, power);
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

    void Injuries::Bullet(std::uint8_t slot, const Character& shooter, float power)
    {
        const auto source = combat.GetShooter();
        if (source != Unassigned || shooter.Type == Character::Player)
        {
            if (!actors.FriendlyFire() || slot == source || (source == Unassigned && network.GetRoom().IsDedicatedServer()))
                return;
        }
        else
        {
            if (!Actors::IsEnemy(shooter) || !shooter.Brain || !shooter.Brain->LiveFire)
                return;
            power *= actors.EnemyDamage();
        }
        Hurt(slot, power);
    }

    void Injuries::Hurt(std::uint8_t slot, float power)
    {
        if (!server || !slot || slot >= Capacity || server != network.GetParticipant(0))
            return;
        const auto* player = network.GetPlayer(slot);
        const auto member = network.GetMember(slot);
        if (!player || player->Down || !player->Ready || player->Joining || !member.ID)
            return;
        auto& victim = patients[member.Index];
        if (victim.Owner != member.ID || victim.Connection != network.GetParticipant(slot))
            return;
        if (!victim.Points.Hurt(power))
            return;
        victim.Damage = std::min(1200.f, victim.Damage + power);
        victim.Pending = true;
        if (!victim.Points.Remaining())
            network.Incapacitate(slot);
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
            if (!member.ID || !peer || !peer->Ready || peer->Joining || peer->Level != local.Level || !network.GetPlacement(slot))
                continue;
            auto& patient = patients[member.Index];
            const auto id = network.GetParticipant(slot);
            if (patient.Owner != member.ID)
                patient = { .Owner = member.ID, .Connection = id };
            else if (patient.Connection != id)
            {
                // Reconnecting does not heal a wound or grant a revival.
                patient.Connection = id;
                patient.Pending = true;
                if (!patient.Points.Remaining())
                    network.Incapacitate(slot);
            }
            patient.Points.Observe(member.ID, local.Difficulty, peer->Down);
            if (network.TakeAction(slot, protocol::Action::Treat))
            {
                if (patient.Points.Injured() && armory.Deposit(slot, { ItemKind::Kit, 0, 1 }, true))
                    patient.Points.Treat(false);
                // Correct predicted healing even for an empty server pouch.
                patient.Pending = true;
            }
            if (patient.Pending)
                Flush(slot);
        }
    }

    void Injuries::Flush(std::uint8_t slot)
    {
        auto& patient = patients[network.GetMember(slot).Index];
        Event event(Operation::Wound);
        protocol::Write(event.Data, 10, patient.Connection);
        protocol::Write(event.Data, 14, patient.Points.Remaining());
        protocol::Write(event.Data, 18, patient.Damage);
        if (events.SendTo(slot, event))
        {
            patient.Pending = false;
            patient.Damage = 0;
        }
    }

    bool Injuries::Injured(std::uint8_t slot) const noexcept
    {
        const auto member = network.GetMember(slot);
        if (!server || !member.ID)
            return false;
        const auto& patient = patients[member.Index];
        return patient.Owner == member.ID && patient.Connection == network.GetParticipant(slot) && patient.Points.Injured();
    }

    bool Injuries::FirstAid(std::uint8_t slot)
    {
        if (!Injured(slot))
            return false;
        auto& patient = patients[network.GetMember(slot).Index];
        if (!patient.Points.Treat(true))
            return false;
        patient.Pending = true;
        return true;
    }

    void Injuries::Defeat(Player& local) const
    {
        if (network.GetRoom().Mode != Role::Guest || !local.Ready || local.Joining)
            return;
        auto* world = World::Get();
        if (!world || world->Level != local.Level)
            return;
        auto& body = world->Local;
        local.Down = 1;
        local.Playing = 0;
        if (body.LifeState == Character::Alive)
            Fall(body);
    }

    void Injuries::Receive(const Event& event, World& world)
    {
        const auto room = network.GetRoom();
        auto& body = world.Local;
        if (event.Type() != Operation::Wound || room.Mode != Role::Guest || event.Actor() || body.LifeState != Character::Alive ||
            protocol::Read<std::uint32_t>(event.Data, 10) != network.GetParticipant(room.Local))
            return;
        const float ceiling = protocol::Read<float>(event.Data, 14);
        const float damage = protocol::Read<float>(event.Data, 18);
        if (!(ceiling >= 0 && ceiling <= 1200 && damage >= 0 && damage <= 1200))
            return;
        // The value already includes accepted healing and every contribution.
        // Reapplying a delta here would double local environmental damage.
        if (!ceiling)
            Fall(body);
        else
            body.Health = ceiling;
    }
}
