#include <multiplayer/campaign/Dedicated.hpp>
#include <multiplayer/campaign/Stage.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/black/Black.hpp>
#include <foundry/black/FrontEnd.hpp>
#include <foundry/ui/screens/PressStartScene.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace multiplayer::campaign
{
    using namespace black;

    Dedicated::Dedicated(ServerPolicy configuration) :
        schedule(std::move(configuration))
    {
    }

    Dedicated::~Dedicated()
    {
        if (active && active.Get() == World::Get() && active->LoadState == UnitSlot::Ready)
            active->Local.Invulnerable = invulnerable;
        if (auto* game = Game::Get(); game && held && game->IsInMission())
            Suspend(*game, false);
        foundry::GAllocator::Free(allocation);
    }

    bool Dedicated::Prepare(Game& game) const
    {
        const auto* front = FrontEnd::Get();
        if (!game.IsInFrontEnd() || !front || !front->Ready || front->PageState != FrontEnd::RunningPage ||
            front->Leaving || !front->GetRequested().empty() || !Input::Map)
            return false;
        if (!*Input::Map)
        {
            if (FrontEnd::StartBootCheckProfile && Input::AssignPlayer())
                FrontEnd::StartBootCheckProfile(GPointer<const char>());
            return false;
        }
        const auto page = front->GetPage();
        return !FrontEnd::SamePage(page, "BootSequence") && !FrontEnd::SamePage(page, foundry::ui::screens::PressStartScene::Movie) &&
               !FrontEnd::SamePage(page, "memcardmessage");
    }

    void Dedicated::Launch(Game& game, std::uint64_t now, bool checkpoint)
    {
        const auto* order = Mission::Levels.Get();
        const auto level = schedule.GetLevel();
        if (!order || !Mission::Restart || !Mission::Continue || !std::ranges::contains(std::span(order, Mission::Count), level))
            return;
        nextLaunch = now + 3000;
        defeated = 0;
        decision = false;
        victory = false;
        schedule.Started();
        Suspend(game, false);
        game.Level = level;
        game.Difficulty = schedule.GetDifficulty();
        game.Stage = 1;
        if (checkpoint)
        {
            // Continue sets Stage at 0x12417A only if the mission recorded a checkpoint.
            Mission::Continue(GPointer<const char>());
        }
        else
        {
            game.NewMission = 1;
            Mission::Restart(GPointer<const char>());
        }
        foundry::Logger::Info("multiplayer: dedicated mission {} difficulty {} stage {}", level, schedule.GetDifficulty(), game.Stage);
    }

    void Dedicated::Suspend(Game& game, bool hold)
    {
        if (hold == held)
            return;
        if (hold)
        {
            if (game.Paused || game.PauseRequest)
                return;
            game.ShowPause = 0;
            game.PauseRequest = 1;
        }
        else if (game.PauseRequest == 1)
            game.PauseRequest = 0;
        else if (game.Paused)
            game.PauseRequest = 2;
        held = hold;
        foundry::Logger::Info("multiplayer: dedicated {}", hold ? "suspended" : "resumed");
    }

    void Dedicated::Leave(Game& game, bool reset)
    {
        Suspend(game, false);
        decision = false;
        defeated = 0;
        if (reset)
            schedule.Reset();
        else
            schedule.Started();
        if (game.IsInMission())
        {
            leaving = true;
            if (game.MissionState.Phase.Get() == &game.Failed)
                Mission::QuitFailed(GPointer<const char>());
            else
                Mission::Quit(GPointer<const char>());
        }
        foundry::Logger::Info("multiplayer: dedicated lobby");
    }

    void Dedicated::Follow(World& world, const Player& player)
    {
        auto& body = world.Local;
        // The native streaming and activation paths use the retail player's position.
        // Keep its controller near a human without moving it for small camera changes.
        const auto& feet = player.Feet;
        if (!Character::Place || !std::ranges::all_of(feet, [](float value)
        {
            return std::abs(value) < 32768.f;
        }) ||
            !std::isfinite(player.Yaw) || std::abs(player.Yaw) > 180.f || std::hypot(body.Position[0] - feet[0], body.Position[1] - feet[1], body.Position[2] - feet[2]) < .35f)
            return;
        if (!landing)
        {
            allocation = foundry::GAllocator::Allocate(sizeof(Vector4) + 15);
            if (!allocation)
                return;
            landing = GPointer<Vector4>((allocation.GetAddress() + 15) & ~15u);
        }
        *landing = { feet[0], feet[1], feet[2], player.Yaw };
        Character::Place(GPointer<Character>::Of(&body), landing);
        body.Controls.Yaw = player.Yaw;
        body.PreviousPosition = body.Position;
    }

    void Dedicated::Update(session::Session& network, Player& local, std::uint64_t now)
    {
        local.Stance &= Player::ImpactReports;
        local.Weapon = 0;
        auto* game = Game::Get();
        if (!game)
            return;
        const bool mission = game->IsInMission();
        network.SetAdministration({ 0, schedule.GetLevel(), schedule.GetDifficulty(), false, mission, decision && mission }, local.Load);
        Commands(*game, network, now);
        if (const auto request = network.TakeOrder())
        {
            ServerCommand command;
            switch (request->Action)
            {
            case Decision::Start:
                command.Type = CommandType::Start;
                command.Level = request->Level;
                command.Difficulty = request->Difficulty;
                break;
            case Decision::Retry:
                command.Type = CommandType::Retry;
                break;
            case Decision::Restart:
                command.Type = CommandType::Restart;
                break;
            case Decision::Lobby:
                command.Type = CommandType::Lobby;
                break;
            }
            if (Execute(*game, command, now))
                foundry::Logger::Info("multiplayer: operator mission action {}", static_cast<unsigned>(request->Action));
        }
        if (game->Next)
            return;
        const auto members = network.GetRoom().Members;
        if (!game->IsInMission())
        {
            active = {};
            held = false;
            leaving = false;
            if (members && schedule.IsQueued() && now >= nextLaunch && Prepare(*game))
                Launch(*game, now);
            return;
        }
        if (leaving)
            return;
        if (game->MissionState.Phase.Get() == &game->Ending || (game->MissionState.Flags & 2))
        {
            if (!victory)
            {
                victory = true;
                schedule.Won(std::span(Mission::Levels.Get(), Mission::Count));
                foundry::Logger::Info("multiplayer: dedicated victory, next level {} queued {}", schedule.GetLevel(), schedule.IsQueued());
            }
            return;
        }
        auto* world = local.Ready ? World::Get() : nullptr;
        if (!world || world->LoadState != UnitSlot::Ready)
            return;
        if (active.Get() != world || load != local.Load)
        {
            active = GPointer<World>::Of(world);
            load = local.Load;
            invulnerable = world->Local.Invulnerable;
            defeated = 0;
        }
        world->Local.Invulnerable = 1;
        const auto occupancy = schedule.Observe(members != 0, now);
        if (occupancy == Occupancy::Reset && !world->Transition)
        {
            Leave(*game, true);
            return;
        }
        const bool failed = game->MissionState.Phase.Get() == &game->Failed;
        if (failed && schedule.GetWipeMode() == WipeMode::Manual)
            decision = true;
        Suspend(*game, !failed && (occupancy == Occupancy::Pause || decision));
        if (held || decision || !members || world->Transition)
        {
            defeated = 0;
            return;
        }
        if (failed)
        {
            if (now >= nextLaunch)
                Launch(*game, now, schedule.GetWipeMode() == WipeMode::Checkpoint);
            return;
        }
        if (!local.Playing)
            return;
        bool allDown = members != 0;
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            if (!(members & (1u << slot)))
                continue;
            const auto* player = network.GetPlayer(slot);
            if (!player || !player->Ready || player->Joining || !player->InMission || player->Level != local.Level)
            {
                allDown = false;
                continue;
            }
            if (player->Down)
                continue;
            allDown = false;
            if (player->Unit == local.Unit)
            {
                Follow(*world, *player);
                break;
            }
        }
        if (!allDown)
            defeated = 0;
        else if (!defeated)
            defeated = now;
        else if (now - defeated >= 2500 && now >= nextLaunch)
        {
            if (schedule.GetWipeMode() == WipeMode::Manual)
            {
                decision = true;
                foundry::Logger::Info("multiplayer: dedicated squad defeated, waiting for operator");
                return;
            }
            Launch(*game, now, schedule.GetWipeMode() == WipeMode::Checkpoint);
        }
    }
}
