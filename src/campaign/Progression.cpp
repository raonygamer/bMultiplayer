#include <multiplayer/campaign/Progression.hpp>

#include <foundry/Logger.hpp>
#include <foundry/black/Black.hpp>
#include <foundry/black/FrontEnd.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/ui/screens/TitleMenuScene.hpp>

#include <array>

namespace multiplayer::campaign
{
    namespace
    {
        /// Disc unit limits by level number, including the unused index two.
        /// @note Unit_01.bin through the last contiguous unit in levels/level_* match on USA and EU.
        constexpr std::array<unsigned, 9> Units = { 1, 5, 0, 5, 7, 7, 7, 3, 7 };

        /// @return True once a player has selected a profile and the title page has settled.
        bool AtTitle()
        {
            using foundry::ui::screens::TitleMenuScene;
            const auto* front = black::FrontEnd::Get();
            return front && front->Ready && front->PageState == black::FrontEnd::RunningPage && front->GetRequested().empty() && !front->Leaving &&
                   black::Input::Map && *black::Input::Map &&
                   (black::FrontEnd::SamePage(front->GetPage(), TitleMenuScene::ContinueMovie) || black::FrontEnd::SamePage(front->GetPage(), TitleMenuScene::NewProfileMovie));
        }
    }

    void Progression::Update(API& network, const Player& local, std::uint64_t now)
    {
        if (network.GetRoom().Mode != Role::Guest)
        {
            *this = {};
            return;
        }
        const auto current = network.GetParticipant(0);
        if (owner != current)
        {
            *this = {};
            owner = current;
        }
        auto* game = black::Game::Get();
        if (!game || game->Next || !black::Mission::Restart || now < nextLoad)
            return;
        const bool menu = game->IsInFrontEnd() && AtTitle();
        if (!menu && (!local.Ready || !game->IsInMission() || game->MissionState.Phase.Get() == &game->Ending || (game->MissionState.Flags & 2)))
            return;
        const auto* host = network.GetPlayer(0);
        if (!host || !host->Ready || !host->InMission || host->Level >= Units.size() || host->Difficulty > 3 || !host->Stage || host->Stage > Units[host->Level] ||
            !host->Unit || host->Unit > Units[host->Level])
            return;
        if (menu && !host->Playing)
            return;
        if (!menu)
        {
            auto* world = black::World::Get();
            if (!world || world->Transition || world->LoadState != black::UnitSlot::Ready || !world->Definition)
                return;
            if (generation != local.Load)
            {
                // A synchronized retry may already have reloaded this copy.
                generation = local.Load;
                followed = host->Load;
            }
            if (local.Level == host->Level && local.Difficulty == host->Difficulty && (!followed || *followed == host->Load))
            {
                followed = host->Load;
                // Travel owns adjacent buffers, including recovery when the host
                // is down and a guest reaches the next checkpoint first.
                if (host->Unit == local.Unit || host->Unit == local.Unit + 1 || local.Unit == host->Unit + 1)
                    return;
            }
        }
        foundry::Logger::Info("multiplayer: joining level {} unit {} difficulty {} load {}", host->Level, host->Unit, host->Difficulty, host->Load);
        followed = host->Load;
        nextLoad = now + 3000;
        game->Level = host->Level;
        game->Difficulty = host->Difficulty;
        game->Stage = 1;
        game->NewMission = 1;
        black::Mission::Restart(black::GPointer<const char>());
        game->Stage = host->Unit;
    }
}
