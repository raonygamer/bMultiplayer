#include <multiplayer/campaign/Simulation.hpp>

#include <foundry/Runtime.hpp>
#include <foundry/fixes/FrameClock.hpp>
#include <foundry/game/PlayerMovement.hpp>
#include <foundry/game/PlayerView.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using protocol::Controls;

    Simulation::Simulation(session::Session& service, const Actors& characters, Armory& armory, Life& recovery, Travel& gates) noexcept :
        network(service),
        actors(characters),
        supplies(armory),
        travel(gates),
        life(recovery)
    {
    }

    bool Simulation::Spawn(black::World& world, std::uint8_t slot, std::uint8_t helper)
    {
        if (helper == Unassigned && network.NeedsSpawn(slot))
        {
            const auto record = network.GetMember(slot);
            const auto& prior = departures[record.Index];
            if (record.ID && record.ID == prior.MemberID && prior.Unit == world.Unit)
                if (const auto point = life.Landings().Reenter(world, slot, prior.Feet))
                    return network.Deploy(slot, *point, prior.Yaw);
        }
        bool occupied = false;
        for (std::uint8_t i = 0; i < Capacity; ++i)
        {
            const auto* member = network.GetPlayer(i);
            if (slot == i || !member || !member->Ready || member->Joining || member->Down || member->Unit != world.Unit || member->Level != world.Level)
                continue;
            occupied = true;
            if (helper != Unassigned && i != helper)
                continue;
            if (const auto start = life.Landings().Landing(world, *member, slot))
            {
                if (!network.Deploy(slot, { (*start)[0], (*start)[1], (*start)[2] }, (*start)[3]))
                    return false;
                travel.Arrived(slot, i);
                return true;
            }
        }
        if (occupied || helper != Unassigned || !network.NeedsSpawn(slot))
            return false;
        // With no living humans the server owns the retail mission entry point.
        // The dedicated simulation itself has no player seat.
        const auto* entry = network.GetSample(0);
        if (!entry || !entry->Ready || entry->Unit != world.Unit || entry->Level != world.Level)
            return false;
        if (network.GetRoom().IsDedicatedServer())
            return network.Deploy(slot, entry->Feet, entry->Yaw);
        if (const auto start = life.Landings().Landing(world, *entry, slot))
            return network.Deploy(slot, { (*start)[0], (*start)[1], (*start)[2] }, (*start)[3]);
        return false;
    }

    void Simulation::Settle(black::World& world, std::uint8_t slot, const Player& player, std::uint64_t now)
    {
        auto& state = controllers[slot];
        const auto placement = network.GetPlacement(slot);
        if (placement != state.Placement || state.Unit != player.Unit)
        {
            state.SettleUntil = placement != state.Placement ? now + 1800 : 0;
            state.Placement = placement;
            state.Movement = {};
            state.Landing = player.Feet;
            state.Unit = player.Unit;
            return;
        }
        if (!placement || player.Down || player.Joining || now >= state.SettleUntil || now < state.Retry)
            return;
        const auto distance = [&](const Vector& point)
        {
            return std::hypot(player.Feet[0] - point[0], player.Feet[1] - point[1], player.Feet[2] - point[2]);
        };
        if (distance(state.Landing) > .5f)
        {
            state.SettleUntil = 0;
            return;
        }
        // Keep the first occupant in place. Moving a waiting teammate can
        // invalidate every landing that used their crossing as its witness.
        // Only simultaneous deployments need a seat-order tie break.
        for (std::uint8_t i = 0; i < Capacity; ++i)
        {
            if (i == slot)
                continue;
            if (i)
            {
                const auto& occupant = controllers[i];
                if (occupant.Participant != network.GetParticipant(i) || occupant.Placement != network.GetPlacement(i) ||
                    occupant.Unit != player.Unit || occupant.SettleUntil > state.SettleUntil ||
                    (occupant.SettleUntil == state.SettleUntil && i > slot))
                    continue;
            }
            const auto* other = network.GetPlayer(i);
            if (!other || !other->Ready || other->Down || other->Joining || other->Unit != player.Unit ||
                other->Level != player.Level || distance(other->Feet) >= .8f || !travel.CanSeparate(slot, player, i))
                continue;
            if (Spawn(world, slot, i))
            {
                state.Movement = {};
                state.Placement = network.GetPlacement(slot);
                state.SettleUntil = 0;
            }
            state.Retry = now + 250;
            break;
        }
    }

    void Simulation::Bind(std::uint8_t slot, const black::Character* body)
    {
        auto& prior = controllers[slot].Binding;
        foundry::game::PlayerBody next;
        if (body && body->TargetID >= 0)
            next = { network.GetMember(slot).ID, body->Object.ID(), network.GetPlacement(slot), body->TargetID };
        if (prior == next)
            return;
        foundry::game::PlayerBodyChanged change;
        change.Context = network.GetContextID();
        change.Connection = network.GetConnectionID(slot);
        if (!change.Connection)
        {
            prior = {};
            return;
        }
        prior = change.Body = next;
        foundry::GetRuntime().GetEvents().Publish(change);
    }

    void Simulation::Drive(std::uint8_t slot, const Player& prior, const black::Character* body, bool enabled, float delta)
    {
        const auto* pad = enabled && body ? network.GetControls(slot) : nullptr;
        Player result;
        result.Feet = prior.Feet;
        if (travel.AtGate(slot, prior))
            result.Waiting = static_cast<std::uint8_t>(prior.Unit + 1);
        if (body)
        {
            for (unsigned i = 0; i < 3; ++i)
            {
                if (!(std::abs(body->Position[i]) < 32768.f))
                    return;
                result.Feet[i] = body->Position[i];
            }
        }
        result.Yaw = prior.Yaw;
        result.Pitch = prior.Pitch;
        result.Stance = prior.Stance & (Player::Crouched | Player::Suppressed);
        result.Weapon = prior.Weapon;
        auto& movement = controllers[slot].Movement;
        if (pad && !(pad->Buttons & Controls::Menu))
        {
            result.Playing = 1;
            result.Yaw = pad->Yaw;
            result.Pitch = pad->Pitch;
            result.Stance = pad->Buttons & (Player::Crouched | Player::Using);
            const auto id = static_cast<std::uint8_t>(pad->Weapon - 1);
            if (pad->Weapon && supplies.Select(slot, id))
            {
                result.Weapon = pad->Weapon;
                if ((pad->Buttons & Controls::Suppressor) && supplies.Deposit(slot, { ItemKind::Suppressor, id, 1 }, false))
                    result.Stance |= Player::Suppressed;
                const bool request = network.TakeAction(slot, protocol::Action::Reload);
                if (supplies.HandleReload(slot, request, (pad->Buttons & Controls::Actions) == Controls::Trigger))
                    result.Stance |= Player::Reloading;
                else
                    result.Stance |= pad->Buttons & (Player::Action & ~Player::Reloading);
            }
            foundry::game::PlayerMovementBuilding step;
            step.Crouched = pad->Buttons & Controls::Crouch;
            step.Limit = step.Crouched ? 2.f : 4.5f;
            if (delta > 0.f && !prior.Joining && result.Weapon)
            {
                step.Context = network.GetContextID();
                step.Connection = network.GetConnectionID(slot);
                step.Placement = network.GetPlacement(slot);
                step.Forward = pad->Forward;
                step.Strafe = pad->Strafe;
                step.Delta = delta;
                step.Aiming = pad->Buttons & Controls::Aim;
                step.Busy = (pad->Buttons & Controls::Actions) || (result.Stance & Player::Action) || result.Weapon != prior.Weapon;
                if (step.Connection)
                    foundry::GetRuntime().GetEvents().Publish(step);
            }
            const auto plan = movement.Advance(*pad, delta > 0.f ? foundry::fixes::FrameClock::GetShare() : 0.f, step.Limit);
            result.Speed = plan.Speed;
            result.Movement = plan.Direction;
        }
        else
            movement = {};
        const auto orientation = Joint::View(result.Yaw, result.Pitch);
        result.View = { orientation.Right, orientation.Up, orientation.Forward, result.Feet };
        const float height = body ? body->Height : 1.8f;
        result.View[3][1] += std::clamp(height - .20f, .85f, 1.45f);
        if (result.Playing && !prior.Joining && result.Weapon && delta > 0.f)
        {
            foundry::game::PlayerViewBuilding view;
            view.Context = network.GetContextID();
            view.Connection = network.GetConnectionID(slot);
            view.Placement = network.GetPlacement(slot);
            view.Delta = delta;
            view.Aiming = pad->Buttons & Controls::Aim;
            view.Frame = { { result.View[0], 0 }, { result.View[1], 0 }, { result.View[2], 0 }, { result.View[3], 0 } };
            if (view.Connection)
            {
                foundry::GetRuntime().GetEvents().Publish(view);
                const auto& frame = view.Frame;
                Joint{ frame.Right.Direction, frame.Up.Direction, frame.Forward.Direction, frame.Position.Direction }.Adjust(result.View);
            }
        }
        network.Resolve(slot, result);
    }

    void Simulation::Update(const Player& local, std::uint64_t now)
    {
        const auto room = network.GetRoom();
        auto* world = room.Mode == Role::Host && local.Ready ? black::World::Get() : nullptr;
        if (!world || world->LoadState != black::UnitSlot::Ready || world->Transition || world->Unit != local.Unit || world->Level != local.Level)
        {
            for (std::uint8_t slot = 1; slot < Capacity; ++slot)
            {
                auto& state = controllers[slot];
                Bind(slot, nullptr);
                state.Movement = {};
                state.Regroup.Cancel();
            }
            return;
        }
        if (authority != network.GetParticipant(0) || load != local.Load)
        {
            departures = {};
            authority = network.GetParticipant(0);
            load = local.Load;
        }
        if (!room.Dedicated)
            life.Landings().Observe(local);
        for (std::uint8_t slot = 1; slot < room.RouteLimit(); ++slot)
        {
            const auto* player = network.GetPlayer(slot);
            const auto id = network.GetParticipant(slot);
            auto& state = controllers[slot];
            if (state.Participant != id || (state.Placement && network.NeedsSpawn(slot)))
            {
                if (state.Participant == id)
                    Bind(slot, nullptr);
                state = {};
                state.Participant = id;
            }
            auto& timer = state.Regroup;
            if (!player || !player->Ready)
            {
                Bind(slot, nullptr);
                state.Movement = {};
                timer.Cancel();
                continue;
            }
            const auto helper = network.Rescuer(slot);
            if (player->Down)
                Bind(slot, nullptr);
            if (network.NeedsSpawn(slot) || helper != Unassigned)
            {
                if (now < state.Retry)
                    continue;
                if (!Spawn(*world, slot, helper))
                {
                    state.Retry = now + 250;
                    continue;
                }
                state.Retry = 0;
                if (helper == Unassigned)
                    timer = {};
                else
                    timer.Cancel();
            }
            const auto* pad = network.GetControls(slot);
            const auto age = network.GetSampleAge(slot);
            constexpr auto Lifetime = session::Session::InputLifetime;
            if (!local.Playing || player->Down || player->Joining || state.Placement != network.GetPlacement(slot) || state.Unit != player->Unit ||
                (pad ? (pad->Buttons & Controls::Menu) != 0 : age <= Lifetime))
                timer.Cancel();
            // Count receipt time only. Dispatch precedes BeginFrame, so even
            // the newest controls can already be one frame old.
            else if (pad && timer.Receive(pad->Buttons & Controls::Regroup, now - age, Lifetime, life.Delay(), pad->Rally))
                Spawn(*world, slot, Unassigned);
            if (local.Playing)
                Settle(*world, slot, *player, now);
            if (!player->Down && network.GetPlacement(slot))
            {
                const auto* body = actors.Simulated(slot);
                Bind(slot, body);
                Drive(slot, *player, body, local.Playing, world->Timer.Delta);
                const auto member = network.GetMember(slot);
                if (member.ID && !player->Joining)
                    departures[member.Index] = { player->Feet, player->Yaw, member.ID, player->Unit };
            }
        }
    }
}
