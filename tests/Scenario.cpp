#include "Scenario.hpp"

#include <multiplayer/campaign/Player.hpp>

#include <foundry/Features.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/black/PickupManager.hpp>
#include <foundry/black/SceneEffects.hpp>
#include <foundry/black/Weapon.hpp>

namespace multiplayer::tests
{
    using namespace black;
    using namespace foundry::debug::http;

    Scenario::Scenario(API& service, const campaign::WorldEvents& campaign) :
        command("bmultiplayer", "scenario", ModCommand::Effect::Change, "Exercise a native co-op transition or inspect the party on a disposable test profile.", [&service, &campaign](const Command& request) -> JSON
    {
        const auto action = request.Arguments.value("action", "status");
        const auto room = service.GetRoom();
        auto* game = Game::Get();
        auto* world = game && game->IsInMission() ? World::Get() : nullptr;
        JSON result = { { "slot", room.Local }, { "members", room.Members }, { "actions", campaign::PlayerSampler::Actions() } };
        if (action == "stop")
        {
            service.Stop();
            return result;
        }
        if (action == "retry" || action == "continue")
        {
            if (!game || game->MissionState.Phase.Get() != &game->Failed)
                return { { "error", "mission not failed" } };
            if (action == "retry")
                Mission::Restart(GPointer<const char>());
            else
                Mission::Continue(GPointer<const char>());
            return result;
        }
        if (!world || world->LoadState != UnitSlot::Ready)
            return result;

        auto& body = world->Local;
        if (action == "down" && body.LifeState == Character::Alive)
        {
            body.Health = 0;
            LookController::Message(GPointer<LookController>::Of(&body.Controls), 5, 0, 0, 0);
        }
        else if (action == "complete")
            GameState::Complete(GPointer<GameState>::Of(&game->MissionState), 0);
        else if (action == "fail")
            GameState::Fail(GPointer<GameState>::Of(&game->MissionState), 0);
        else if (action != "status")
            return { { "error", "invalid operation for the current state" } };

        result["level"] = world->Level;
        result["unit"] = world->Unit;
        result["stage"] = world->Stage;
        result["state"] = body.LifeState;
        result["health"] = body.Health;
        if (auto weapon = body.Carried.Weapon; weapon && weapon->Primary)
            result["rounds"] = weapon->Primary->Rounds;
        result["player"] = body.Object.ID();
        result["position"] = body.Position;
        result["hud"] = foundry::GetRuntime().GetFeatures().GetInterface().GetHUD().IsPlayerHUDShown();
        result["controller"] = body.Brain ? body.Brain.GetAddress() - GPointer<Character>::Of(&body).GetAddress() : 0;
        result["control"] = body.Brain.GetAddress() == GPointer<LookController>::Of(&body.Controls).GetAddress();
        result["spectating"] = campaign.GetLife().Watching();
        result["rescue"] = campaign.GetLife().Progress();
        result["paused"] = game->Paused;
        result["flags"] = game->MissionState.Flags;
        result["step"] = game->MissionState.Step;
        result["failed"] = game->MissionState.Phase.Get() == &game->Failed;
        result["ending"] = game->MissionState.Phase.Get() == &game->Ending;
        if (*SceneEffects::Current)
            result["filter"] = (*SceneEffects::Current)->ScreenEffect;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            if (const auto* peer = service.GetPlayer(slot))
                result["players"].push_back({ { "slot", slot }, { "ready", peer->Ready }, { "joining", peer->Joining }, { "down", peer->Down }, { "playing", peer->Playing }, { "stance", peer->Stance }, { "load", peer->Load }, { "unit", peer->Unit }, { "feet", peer->Feet } });
        return result;
    })
    {
    }
}
