#include <multiplayer/campaign/Dedicated.hpp>
#include <multiplayer/campaign/Stage.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/black/Black.hpp>
#include <foundry/black/FrontEnd.hpp>
#include <foundry/ui/screens/PressStartScene.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace multiplayer::campaign
{
    using namespace black;

    Dedicated::Dedicated(unsigned resource, unsigned mode)
    {
        if (!ValidStage(resource, 1) || mode > 3)
            throw std::invalid_argument("invalid dedicated mission or difficulty");
        level = static_cast<std::uint8_t>(resource);
        difficulty = static_cast<std::uint8_t>(mode);
    }

    Dedicated::~Dedicated()
    {
        if (active && active.Get() == World::Get() && active->LoadState == UnitSlot::Ready)
            active->Local.Invulnerable = invulnerable;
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

    void Dedicated::Launch(Game& game, std::uint64_t now)
    {
        const auto* order = Mission::Levels.Get();
        if (!order || !Mission::Restart || !std::ranges::contains(std::span(order, Mission::Count), level))
            return;
        nextLaunch = now + 3000;
        defeated = 0;
        game.Level = level;
        game.Difficulty = difficulty;
        game.Stage = 1;
        game.NewMission = 1;
        foundry::Logger::Info("multiplayer: dedicated mission {} difficulty {}", level, difficulty);
        Mission::Restart(GPointer<const char>());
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
            const auto memory = foundry::GAllocator::Allocate(sizeof(Vector4) + 15);
            if (!memory)
                return;
            landing = GPointer<Vector4>((memory.GetAddress() + 15) & ~15u);
        }
        *landing = { feet[0], feet[1], feet[2], player.Yaw };
        Character::Place(GPointer<Character>::Of(&body), landing);
        body.Controls.Yaw = player.Yaw;
        body.PreviousPosition = body.Position;
    }

    void Dedicated::Update(const API& network, Player& local, std::uint64_t now)
    {
        local.Stance &= Player::ImpactReports;
        local.Weapon = 0;
        auto* game = Game::Get();
        if (!game || game->Next)
            return;
        const auto members = network.GetRoom().Members;
        if (!game->IsInMission())
        {
            active = {};
            if (members && now >= nextLaunch && Prepare(*game))
                Launch(*game, now);
            return;
        }
        auto* world = local.Ready ? World::Get() : nullptr;
        if (!world || world->Transition || world->LoadState != UnitSlot::Ready)
            return;
        if (active.Get() != world || load != local.Load)
        {
            active = GPointer<World>::Of(world);
            load = local.Load;
            invulnerable = world->Local.Invulnerable;
            defeated = 0;
        }
        world->Local.Invulnerable = 1;
        if (game->MissionState.Phase.Get() == &game->Failed)
        {
            if (members && now >= nextLaunch)
                Launch(*game, now);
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
            Launch(*game, now);
    }
}
