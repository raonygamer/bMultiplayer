#include <multiplayer/campaign/Health.hpp>
#include <multiplayer/campaign/Life.hpp>

#include <foundry/Features.hpp>
#include <foundry/Logger.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/black/AI.hpp>
#include <foundry/black/SceneEffects.hpp>
#include <foundry/input/Controls.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// @param world Active mission.
        /// @return Number of objectives which have reached their terminal state.
        unsigned Completed(const World& world)
        {
            unsigned count = 0;
            if (world.Objectives && world.ObjectiveCount <= 4096)
                for (std::uint32_t i = 0; i < world.ObjectiveCount; ++i)
                    count += world.Objectives[i].State == 3;
            return count;
        }

        /// @param peer Last sample from a different seat.
        /// @param level Current mission.
        /// @return Whether this player can keep the squad alive.
        bool Supporting(const Player& peer, std::uint8_t level)
        {
            return !peer.Down && ((peer.Ready && peer.Level == level) || peer.Joining);
        }

        /// Stops the persistent death filter without clearing other scripted effects.
        void ClearDeathEffect()
        {
            const auto current = *SceneEffects::Current;
            if (!current || current->ScreenEffect != 9)
                return;
            current->Colour = *SceneEffects::Neutral;
            current->Blend = 0;
            current->ScreenEffect = 0;
            current->Previous = 0;
        }
    }

    Life::Life(API& service, Travel& travel, const RoomSettings& settings, const Actors& actors, Sightline& sight) :
        network(service),
        rules(settings),
        binding(foundry::GetRuntime().GetFeatures().GetSettings(), "bmultiplayer", "regroup", { "bmultiplayer/regroup", foundry::input::DesktopKeys::Code("J"), -1 }, foundry::input::ButtonBit(14) | foundry::input::ButtonBit(15)),
        spectator(actors, sight),
        rally(service, travel)
    {
        binding.SetActive(false);
    }

    bool Life::Install(foundry::HookGroup& hooks)
    {
        if (!LookController::Message || !LookController::Enter || !DeathController::Update || !SceneEffects::Current || !SceneEffects::Neutral || !Character::Place || !GameState::Fail)
            return false;

        hooks.HookFunction(LookController::Message, [this](auto& original, GPointer<LookController> controller, std::uint32_t kind, std::uint32_t first, std::uint32_t second, std::uint32_t third)
        {
            auto* world = kind == 5 && controller && network.GetRoom().Local < Capacity ? World::Get() : nullptr;
            if (!world || controller->Body.Get() != &world->Local || !HasSupport(world->Level))
                return original(controller, kind, first, second, third);

            if (world->Local.LifeState == Character::Alive)
                name = world->Local.Object.Key;
            const auto sequence = controller->DeathSequence;
            if (sequence > 0)
                controller->DeathSequence = 0;
            original(controller, kind, first, second, third);
            controller->DeathSequence = sequence;
        });
        hooks.HookFunction(LookController::Enter, [this](auto& original, GPointer<LookController> controller)
        {
            if (!controller || !Holding() || controller->Body.Get() != &World::Get()->Local)
                original(controller);
        });
        hooks.HookFunction(DeathController::Update, [this](auto& original, GPointer<DeathController> controller)
        {
            auto* world = World::Get();
            auto* game = Game::Get();
            if (!world || !game || controller.Get() != &world->Local.Fall || !Holding())
                return original(controller);

            const auto request = game->PauseRequest;
            const auto show = game->ShowPause;
            original(controller);
            if (!request && game->PauseRequest == 1)
            {
                game->PauseRequest = 0;
                game->ShowPause = show;
            }
        });
        return spectator.Install(hooks);
    }

    void Life::Apply(const protocol::Feedback& update, Player& local)
    {
        if (network.GetRoom().Mode != Role::Guest || !local.Ready || local.Joining || !update.Placement)
            return;
        auto* world = World::Get();
        auto* game = Game::Get();
        if (!game || !world || world->Level != local.Level || game->Next || !game->IsInMission())
            return;
        auto& body = world->Local;
        if (update.Down())
        {
            local.Down = 1;
            local.Playing = 0;
            if (body.LifeState == Character::Alive)
            {
                body.Health = 0;
                foundry::Logger::Info("multiplayer: downed by server fire");
                LookController::Message(GPointer<LookController>::Of(&body.Controls), 5, 0, 0, 0);
            }
            return;
        }
        // Life and position share one sequence. A delayed fall can never
        // overtake the placement which released it, even across a unit gate.
        if ((body.LifeState == 2 || body.LifeState == 3) && down && !world->Transition &&
            world->LoadState == UnitSlot::Ready && world->Unit == update.Unit)
            Revive(*world, *game, nullptr, (update.Flags & protocol::Feedback::Checkpoint) != 0, update.Health);
        if (body.LifeState == Character::Alive)
        {
            local.Down = 0;
            body.Health = update.Health;
        }
    }

    bool Life::HasSupport(std::uint8_t level) const
    {
        const auto room = network.GetRoom();
        if (room.Local >= Capacity)
            return false;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            if (slot == room.Local)
                continue;
            const auto* peer = network.GetPlayer(slot);
            if (peer && Supporting(*peer, level))
                return true;
            // A missing camera sample is not a death. Membership outlives
            // the camera, but a departure or a new occupant invalidates it.
            if (!peer && support[slot] && network.GetParticipant(slot) == support[slot])
                return true;
        }
        // An open room can be joined after the host falls. A departing last
        // teammate, on the other hand, must not leave a held death behind.
        return !supported && room.Mode == Role::Host && room.Members == 1;
    }

    bool Life::Holding() const
    {
        const auto* game = Game::Get();
        const auto* world = game && game->IsInMission() && !game->Next ? World::Get() : nullptr;
        if (!world || (world->Local.LifeState != 2 && world->Local.LifeState != 3))
            return false;
        return HasSupport(world->Level);
    }

    bool Life::Revive(World& world, Game& game, const Player* helper, bool checkpoint, float points)
    {
        auto& body = world.Local;
        const auto own = GPointer<LookController>::Of(&body.Controls);
        const auto fall = GPointer<DeathController>::Of(&body.Fall);
        if (body.Brain.GetAddress() != own.GetAddress() && body.Brain.GetAddress() != fall.GetAddress())
            return false;
        const auto room = network.GetRoom();
        const auto start = helper ? rally.Landing(world, *helper, room.Local) : std::nullopt;
        if (room.Mode == Role::Host && checkpoint && !start)
            return false;
        if (body.Brain.GetAddress() == fall.GetAddress() && fall->Methods && fall->Methods->Leave)
            fall->Methods->Leave(fall);
        body.Brain = own.As<AIBrain>();
        body.LifeState = Character::Alive;
        body.Object.Key = name;
        body.Health = points;
        if (game.PauseRequest == 1 || game.Paused)
            game.PauseRequest = game.Paused ? 2 : 0;
        game.ShowPause = 0;
        if (game.Sequence == 1)
            game.Sequence = 0;
        ClearDeathEffect();
        spectator.Stop();
        down = false;
        rescues = {};
        if (start)
            rally.Move(world, *helper, *start);
        foundry::Logger::Info("multiplayer: revived by {}, health {:.0f}", checkpoint ? "checkpoint" : "teammate", body.Health);
        return true;
    }

    std::uint16_t Life::Delay() const noexcept
    {
        const auto& current = rules.Get();
        return current ? current->RegroupDelay : ServerRules::NoRegroup;
    }

    void Life::ApplyInput(protocol::Controls& pad) const noexcept
    {
        pad.Rally = menuSerial;
        if (holding && !(pad.Buttons & protocol::Controls::Menu))
            pad.Buttons |= protocol::Controls::Regroup;
    }

    bool Life::CanRegroup() const
    {
        if (Delay() == ServerRules::NoRegroup)
            return false;
        const auto room = network.GetRoom();
        const auto* player = network.GetPlayer(room.Local);
        if (!player || !player->Ready || player->Down || player->Joining)
            return false;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto* other = network.GetPlayer(slot);
            if (slot != room.Local && other && other->Ready && !other->Down && !other->Joining && other->Level == player->Level && other->Unit == player->Unit)
                return true;
        }
        return false;
    }

    bool Life::PollRegroup(bool enabled, std::uint64_t now)
    {
        auto* controls = foundry::GetRuntime().GetFeatures().GetControls();
        const bool active = enabled && controls && controls->GetInput().IsFocused() && !controls->GetWindow().IsMenu() &&
                            !controls->GetWindow().IsInputReserved() && CanRegroup();
        binding.SetActive(active);
        holding = false;
        if (!active)
        {
            shortcut.Cancel();
            if (!CanRegroup())
                regroup = false;
            return false;
        }
        const auto sources = binding.GetSources();
        holding = sources.Desktop || sources.Controller;
        if (regroup)
        {
            regroup = false;
            ++menuSerial;
        }
        return shortcut.Step(sources.Desktop, sources.Controller, now, Delay(), menuSerial) && network.GetRoom().Mode == Role::Host;
    }

    void Life::Reset()
    {
        binding.SetActive(false);
        shortcut = {};
        spectator.Stop();
        rally.Reset();
        support = {};
        menuSerial = 0;
        down = supported = regroup = holding = false;
        name = {};
        health = 0;
        rescues = {};
    }

    void Life::Update(const Player& local, std::uint64_t now, bool allowView)
    {
        const auto room = network.GetRoom();
        auto* world = local.Ready ? World::Get() : nullptr;
        auto* game = Game::Get();
        const bool ready = world && game && !game->Next && game->IsInMission() && world->LoadState == UnitSlot::Ready;
        if (!ready || local.Load != load)
        {
            Reset();
            load = local.Load;
            if (!ready)
                return;
        }
        if (room.Mode == Role::Host)
        {
            bool fallen = false;
            for (std::uint8_t i = 1; i < Capacity && !fallen; ++i)
                if (const auto* patient = network.GetPlayer(i))
                    fallen = patient->Down;
            recovery.Update(network, local, fallen ? Completed(*world) : 0, now);
        }
        auto& body = world->Local;
        if (room.GetLocalPlayer() >= Capacity)
        {
            const bool release = down;
            Reset();
            if (release && (body.LifeState == 2 || body.LifeState == 3))
                GameState::Fail(GPointer<GameState>::Of(&game->MissionState), 0);
            return;
        }
        supported |= room.Members != (1u << room.Local);
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            if (slot == room.Local || !(room.Members & (1u << slot)))
                support[slot] = 0;
            else if (const auto* peer = network.GetPlayer(slot))
                support[slot] = Supporting(*peer, world->Level) ? network.GetParticipant(slot) : 0;
        }
        const bool eligible = PollRegroup(local.Playing && body.LifeState == Character::Alive && !game->Paused && !world->Transition, now);
        if (body.LifeState != 2 && body.LifeState != 3)
        {
            if (body.LifeState == Character::Alive)
            {
                if (eligible)
                {
                    for (std::uint8_t slot = 0; slot < Capacity; ++slot)
                    {
                        const auto* peer = network.GetPlayer(slot);
                        if (slot != room.Local && peer && peer->Ready && !peer->Joining && !peer->Down && rally.Place(*world, *peer))
                            break;
                    }
                }
                health = std::max(health, body.Health);
                name = body.Object.Key;
            }
            if (down)
                rescues = {};
            down = false;
            spectator.Stop();
            return;
        }
        if (game->MissionState.Phase.Get() == &game->Failed || game->MissionState.Phase.Get() == &game->Ending)
        {
            spectator.Stop();
            return;
        }
        if (!down)
        {
            downAt = now;
            landingAt = 0;
            down = true;
            unit = local.Unit;
            completed = Completed(*world);
            foundry::Logger::Info("multiplayer: down in unit {}", unit);
        }
        if (!HasSupport(world->Level))
        {
            spectator.Stop();
            if (!(game->MissionState.Flags & 3) && room.Mode == Role::Host)
                GameState::Fail(GPointer<GameState>::Of(&game->MissionState), 0);
            return;
        }
        if (game->Sequence == 1)
            game->Sequence = 0;
        const bool checkpoint = room.Mode == Role::Host && (Completed(*world) > completed || local.Unit > unit);
        const float points = Health::AtPercent(local.Difficulty, rules.RespawnPercent());
        bool blocked = false;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto* peer = network.GetPlayer(slot);
            auto& hold = rescues[slot];
            if (slot == room.Local || !peer || peer->Down || !peer->Ready || peer->Level != local.Level || peer->Joining)
            {
                hold = {};
                continue;
            }
            if (room.Mode == Role::Host && (checkpoint || peer->Unit > unit) && peer->Unit == local.Unit && !world->Transition && now >= landingAt)
            {
                if (Revive(*world, *game, peer, true, points))
                    return;
                blocked = true;
            }
            const bool helping = (peer->Stance & Player::Using) && network.GetSampleAge(slot) <= Rescue::Freshness && Rescue::InReach(local, *peer);
            const bool complete = hold.Step(helping ? network.GetParticipant(slot) : 0, now);
            // Remote progress is visual feedback. Only the server can release a guest.
            if (room.Mode == Role::Host && complete && Revive(*world, *game, peer, false, points))
                return;
        }
        if (blocked)
            landingAt = now + 250;
        if (now - downAt >= Rescue::Duration)
        {
            ClearDeathEffect();
            body.Health = std::max(health, 1.f);
            auto* controls = foundry::GetRuntime().GetFeatures().GetControls();
            const bool focused = allowView && !game->Paused && !game->Stalled && controls && controls->GetInput().IsFocused() &&
                                 !controls->GetWindow().IsMenu() && !controls->GetWindow().IsInputReserved();
            spectator.Update(network, *world, local, now, focused);
        }
    }

    std::uint8_t Life::Watching() const noexcept
    {
        return spectator.Target();
    }

    float Life::Progress() const noexcept
    {
        float best = 0.f;
        for (const auto& hold : rescues)
            best = std::max(best, hold.Progress());
        return best;
    }
}
