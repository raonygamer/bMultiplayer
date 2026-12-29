#include <multiplayer/campaign/Objectives.hpp>
#include <multiplayer/campaign/Outcome.hpp>
#include <multiplayer/campaign/Scorecard.hpp>
#include <multiplayer/campaign/Stage.hpp>

#include <foundry/Logger.hpp>
#include <foundry/black/Objective.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using namespace black;

    using protocol::MissionResult;
    static_assert(MissionResult::Offset + sizeof(MissionResult) <= std::tuple_size_v<decltype(Event::Data)>);
    static_assert(3 + sizeof(MissionResult) <= protocol::MaxValue);

    Outcome::Outcome(API& service, Events& channel, Life& recovery, Scorecard& ledger) :
        network(service),
        events(channel),
        life(recovery),
        scores(ledger)
    {
    }

    bool Outcome::Install(foundry::HookGroup& hooks)
    {
        if (!GameState::Fail || !GameState::Complete || !Mission::Continue || !Mission::Restart || !Mission::Quit || !Mission::QuitFailed)
            return false;
        hooks.HookFunction(GameState::Fail, [this](auto& original, GPointer<GameState> state, std::uint32_t argument)
        {
            if (!state || Allow(*state, Request::Fail))
                original(state, argument);
        });
        hooks.HookFunction(GameState::Complete, [this](auto& original, GPointer<GameState> state, std::uint32_t argument)
        {
            if (!state || Allow(*state, Request::Complete))
                original(state, argument);
        });
        hooks.HookFunction(Mission::Continue, [this](auto& original, GPointer<const char> parameters)
        {
            // 0x12417A selects the saved checkpoint at the end of Continue.
            original(parameters);
            Send(Request::Continue);
        });
        hooks.HookFunction(Mission::Restart, [this](auto& original, GPointer<const char> parameters)
        {
            Send(Request::Restart);
            original(parameters);
        });
        const auto quit = [this](auto& original, GPointer<const char> parameters)
        {
            Leave();
            original(parameters);
        };
        hooks.HookFunction(Mission::Quit, quit);
        hooks.HookFunction(Mission::QuitFailed, quit);
        return true;
    }

    void Outcome::Leave()
    {
        if (applying)
            return;
        if (network.GetRoom().Mode == Role::Guest)
            network.Stop();
        else
            Send(Request::Quit);
    }

    void Outcome::Send(Request request)
    {
        const auto room = network.GetRoom();
        if (applying || room.Mode != Role::Host)
            return;
        if (request == Request::Continue)
            scores.Continue();
        MissionResult report;
        if (request == Request::Complete)
        {
            scores.Capture(report);
            const auto score = *MissionScore::Current;
            if (score && score->Values)
            {
                // Objective::Advance sets the clear flag at 0x1BA56A immediately
                // before requesting completion. Reports read it at 0x1F5C55.
                report.Objectives.Version = 1;
                std::copy_n(score->Values->Counts.begin(), report.Objectives.Counts.size(), report.Objectives.Counts.begin());
                if (!report.Objectives.Valid())
                    report.Objectives = {};
            }
        }
        // A guest in its loading screen cannot yet receive a world event.
        // Retain the outcome until that copy can leave the level safely.
        if (request == Request::Quit || request == Request::Complete || request == Request::Fail)
        {
            if (const auto* host = network.GetSample(0))
            {
                std::array<std::uint8_t, 3 + sizeof(report)> state = { host->LoadLevel, host->Load, static_cast<std::uint8_t>(request) };
                protocol::Write(state, 3, report);
                network.Publish(protocol::FlowChannel, Bytes(state).first(request == Request::Complete ? state.size() : 3));
            }
        }
        if (room.Members == 1 || request == Request::Quit)
            return;
        Event event(Operation::Flow);
        event.Data[7] = static_cast<std::uint8_t>(request);
        if (const auto* game = Game::Get(); request == Request::Continue && game && ValidStage(game->Level, game->Stage))
            event.Data[9] = game->Stage;
        if (request == Request::Complete)
            protocol::Write(event.Data, MissionResult::Offset, report);
        events.Post(event);
        foundry::Logger::Info("multiplayer: mission request {}", event.Data[7]);
    }

    bool Outcome::Allow(GameState& state, Request request)
    {
        const auto* game = Game::Get();
        if (applying || !game || &game->MissionState != &state || !game->IsInMission())
            return true;
        const auto room = network.GetRoom();
        if (room.Local >= Capacity)
            return true;
        if (request == Request::Fail && life.Holding())
            return false;
        // The host owns the outcome for the entire membership. A stale pose
        // after two seconds does not release a guest from the session.
        if (room.Mode == Role::Guest)
            return false;
        if (!(state.Flags & 3) && state.Phase.Get() != &game->Failed && state.Phase.Get() != &game->Ending)
            Send(request);
        return true;
    }

    void Outcome::Apply(const Event& event)
    {
        if (event.Actor() == 0 && network.GetRoom().Mode == Role::Guest)
        {
            const auto request = static_cast<Request>(event.Data[7]);
            Apply(request, request == Request::Complete ? protocol::Read<MissionResult>(event.Data, MissionResult::Offset) : MissionResult{}, event.Data[9]);
        }
    }

    void Outcome::Apply(Request request, const MissionResult& report, std::uint8_t stage)
    {
        auto* game = Game::Get();
        if (!game || !game->IsInMission() || game->Next)
            return;
        if (request == Request::Continue || request == Request::Restart)
        {
            checkpoint = ValidStage(game->Level, stage) ? stage : 0;
            pending = request;
            return;
        }
        auto& state = game->MissionState;
        if (request == Request::Quit && state.Phase.Get() != &game->Ending && !(state.Flags & 2))
        {
            applying = true;
            if (state.Phase.Get() == &game->Failed)
                Mission::QuitFailed(GPointer<const char>());
            else
                Mission::Quit(GPointer<const char>());
            applying = false;
            foundry::Logger::Info("multiplayer: returning to the multiplayer room");
            return;
        }
        if ((request != Request::Fail && request != Request::Complete) || (state.Flags & 3) || state.Phase.Get() == &game->Failed || state.Phase.Get() == &game->Ending)
            return;
        applying = true;
        if (request == Request::Fail)
            GameState::Fail(GPointer<GameState>::Of(&state), 0);
        else
        {
            scores.Finish(report);
            Objectives::Finish(report.Objectives);
            GameState::Complete(GPointer<GameState>::Of(&state), 0);
        }
        applying = false;
        foundry::Logger::Info("multiplayer: applied mission request {}", static_cast<unsigned>(request));
    }

    void Outcome::Update(const Player& local, Game& game, std::uint64_t now)
    {
        if (local.Load != load || network.GetRoom().Mode != Role::Guest)
        {
            pending = Request::None;
            fallback = 0;
            load = local.Load;
        }
        if (game.Next || !game.IsInMission() || network.GetRoom().Mode != Role::Guest)
            return;
        if (network.GetRoom().IsDenied())
        {
            pending = Request::None;
            Apply(Request::Quit, {});
            return;
        }
        const auto* host = network.GetSample(0);
        const auto state = host && !host->Playing ? network.GetValue(protocol::FlowChannel) : Bytes{};
        const bool reported = state.size() == 3 + sizeof(MissionResult);
        if ((state.size() == 3 || reported) && state[0] == local.Level && state[1] == host->Load &&
            reported == (state[2] == MissionResult::Complete))
        {
            // The reliable request follows any objective changes on the same
            // tick. Reserve the retained copy for a missed or late load.
            const auto request = static_cast<Request>(state[2]);
            if (!fallback)
                fallback = now + 1000;
            if (request == Request::Quit || (now >= fallback && (request == Request::Complete || request == Request::Fail)))
                Apply(request, reported ? protocol::Read<MissionResult>(state, 3) : MissionResult{});
        }
        else
            fallback = 0;
        if (pending == Request::None || game.Next || game.MissionState.Phase.Get() != &game.Failed)
            return;
        applying = true;
        foundry::Logger::Info("multiplayer: applying retry {}", static_cast<unsigned>(pending));
        if (pending == Request::Continue)
        {
            Mission::Continue(GPointer<const char>());
            // A late arrival may have no checkpoint or a different one. BLACK
            // loads Stage on its next update, after the menu handler returns.
            if (checkpoint)
                game.Stage = checkpoint;
        }
        else
            Mission::Restart(GPointer<const char>());
        applying = false;
        pending = Request::None;
    }
}
