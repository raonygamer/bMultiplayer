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
        auto* game = black::Game::Get();
        if (!game || game->Next || !black::Mission::Restart || now < nextLoad)
            return;
        const bool menu = game->IsInFrontEnd() && AtTitle();
        if (menu && playing)
        {
            network.Stop();
            *this = {};
            return;
        }
        if (!menu && (!local.Ready || !game->IsInMission()))
            return;
        const auto* host = network.GetPlayer(0);
        if (!host || !host->Ready || !host->InMission || host->Level >= Units.size() || host->Difficulty > 3 || !host->Stage || host->Stage > Units[host->Level] ||
            !host->Unit || host->Unit > Units[host->Level])
            return;
        if (!menu)
        {
            playing = true;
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
                if (host->Unit == local.Unit)
                    return;
                if (host->Unit == local.Unit + 1 && black::World::Advance)
                {
                    auto& spare = world->Slots[1 - world->GetSlot()];
                    if (spare.Resident == host->Unit && spare.IsSettled())
                    {
                        black::World::Advance(black::GPointer<black::World>::Of(world), host->Unit);
                        nextLoad = now + 1000;
                    }
                    return;
                }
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
