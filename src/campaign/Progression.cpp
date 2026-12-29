#include <multiplayer/Mission.hpp>
#include <multiplayer/Rules.hpp>
#include <multiplayer/campaign/Pause.hpp>
#include <multiplayer/campaign/Progression.hpp>
#include <multiplayer/campaign/Stage.hpp>

#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/black/Black.hpp>
#include <foundry/black/FrontEnd.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>
#include <foundry/ui/screens/TitleMenuScene.hpp>

#include <bjit/hook/Manager.hpp>

namespace multiplayer::campaign
{
    namespace
    {
        /// BLACK's first read of SilverWeapons after deciding both loadout bonuses.
        /// EBP holds the world before the mission builds its resource lists.
        constinit const foundry::game::CodeSite Loadout = { { 0x001EE201 }, "8A AD B0 5C 00 00 66 0F BE D2 BF 0C 00 00 00" };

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

    bool Progression::Install(foundry::HookGroup& hooks, API& network)
    {
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "campaign loadout", { &Loadout, 1 }))
            return false;
        hooks.HookInstruction(Loadout.Address, [this, &network](bjit::hook::InstructionContext& cpu)
        {
            const black::GPointer<black::World> world(cpu.GetRegister(bjit::guest::Register::EBP));
            const auto mode = network.GetRoom().Mode;
            if (mode == Role::Host)
            {
                if (const auto rules = ServerRules::Decode(network.GetValue(ServerRules::Channel)); rules && rules->M16A2 != RuleMode::Campaign)
                    world->BonusM16A2 = rules->M16A2 == RuleMode::On;
                return;
            }
            // Guests use the bonus the host actually loaded, including a late join after a rule change.
            if (!followed || !owner || owner != network.GetParticipant(0) || mode != Role::Guest)
                return;
            world->SilverWeapons = variant;
            world->BonusM16A2 = bonus;
        });
        return true;
    }

    bool Progression::Attached(const API& network, const Player& local) const noexcept
    {
        const auto* host = network.GetSample(0);
        return host && host->Ready && owner == network.GetParticipant(0) && followed == host->Load &&
               local.Ready && local.Level == host->Level && local.Difficulty == host->Difficulty && departing != local.Load;
    }

    void Progression::Update(API& network, const Player& local, std::uint64_t now)
    {
        if (network.GetRoom().Mode != Role::Guest)
        {
            *this = {};
            return;
        }
        if (departing && (!local.Ready || *departing != local.Load))
            departing.reset();
        const auto current = network.GetParticipant(0);
        // Keep the attached mission across a timeout. A different host may use the
        // same endpoint, level and load number, but owns a different world.
        const auto* host = network.GetSample(0);
        if (!current || !host)
        {
            interrupted |= followed.has_value() && local.Ready;
            return;
        }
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
        if (!host->Ready || !host->InMission || host->Difficulty > 3 || !ValidStage(host->Level, host->Stage) || !ValidStage(host->Level, host->Unit))
            return;
        // A paused mission can still supply the join baseline. Other
        // non-playing states include a wipe and the end-of-level fade.
        if ((menu || !followed) && !host->Playing && !Pause::HostLock(network, *host).value_or(false))
            return;
        if (!menu)
        {
            auto* world = black::World::Get();
            if (!world || world->Transition || world->LoadState != black::UnitSlot::Ready || !world->Definition)
                return;
            if (followed && generation != local.Load)
            {
                // A synchronized retry may already have reloaded this copy.
                generation = local.Load;
                followed = host->Load;
            }
            // Only an interrupted guest can fail locally. During a normal team wipe
            // its failure event may arrive before the host's next player sample.
            const bool failed = game->MissionState.Phase.Get() == &game->Failed;
            const bool stranded = interrupted && failed && host->Playing && !host->Down;
            if (!local.Down && !failed)
                interrupted = false;
            if (!stranded && local.Level == host->Level && local.Difficulty == host->Difficulty && followed == host->Load)
            {
                // Travel owns adjacent buffers, including recovery when the host
                // is down and a guest reaches the next checkpoint first.
                if (host->Unit == local.Unit || host->Unit == local.Unit + 1 || local.Unit == host->Unit + 1)
                    return;
            }
        }
        // Values and the first player sample are separate datagrams. Let
        // interested mods obtain their settings before BLACK builds the level.
        if (!deadline || preparing != host->Load)
        {
            preparing = host->Load;
            deadline = now + 1500;
        }
        MissionJoining joining(*host, now >= deadline);
        foundry::GetRuntime().GetEvents().Publish(joining);
        if (joining.Defer && !joining.Final)
            return;
        deadline = 0;
        interrupted = false;
        variant = host->Variant;
        bonus = host->BonusM16A2;
        foundry::Logger::Info("multiplayer: joining level {} unit {} difficulty {} load {}", host->Level, host->Unit, host->Difficulty, host->Load);
        followed = host->Load;
        if (local.Ready)
            departing = local.Load;
        nextLoad = now + 3000;
        game->Level = host->Level;
        game->Difficulty = host->Difficulty;
        game->Stage = 1;
        game->NewMission = 1;
        black::Mission::Restart(black::GPointer<const char>());
        game->Stage = host->Unit;
    }
}
