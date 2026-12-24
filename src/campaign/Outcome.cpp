#include <multiplayer/campaign/Outcome.hpp>

#include <foundry/Logger.hpp>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// Last terminal decision, keyed by mission and host generation.
        constexpr std::uint32_t FlowChannel = 0x574F4C46; // FLOW
    }

    Outcome::Outcome(API& service, Events& channel, Life& recovery) :
        network(service),
        events(channel),
        life(recovery)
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
            Send(Request::Continue);
            original(parameters);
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
        // A guest in its loading screen cannot yet receive a world event.
        // Retain the outcome until that copy can leave the level safely.
        if (request == Request::Quit || request == Request::Complete || request == Request::Fail)
        {
            if (const auto* host = network.GetPlayer(0))
            {
                const std::array state = { host->LoadLevel, host->Load, static_cast<std::uint8_t>(request) };
                network.Publish(FlowChannel, state);
            }
        }
        if (room.Members == 1 || request == Request::Quit)
            return;
        Event event(Operation::Flow);
        event.Data[7] = static_cast<std::uint8_t>(request);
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
        if (room.Mode == Role::Guest && network.GetPlayer(0))
            return false;
        if (!(state.Flags & 3) && state.Phase.Get() != &game->Failed && state.Phase.Get() != &game->Ending)
            Send(request);
        return true;
    }

    void Outcome::Apply(const Event& event)
    {
        if (event.Actor() == 0 && network.GetRoom().Mode == Role::Guest)
            Apply(static_cast<Request>(event.Data[7]));
    }

    void Outcome::Apply(Request request)
    {
        auto* game = Game::Get();
        if (!game || !game->IsInMission() || game->Next)
            return;
        if (request == Request::Continue || request == Request::Restart)
        {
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
            foundry::Logger::Info("multiplayer: returning to the host's room");
            return;
        }
        if ((request != Request::Fail && request != Request::Complete) || (state.Flags & 3) || state.Phase.Get() == &game->Failed || state.Phase.Get() == &game->Ending)
            return;
        applying = true;
        if (request == Request::Fail)
            GameState::Fail(GPointer<GameState>::Of(&state), 0);
        else
            GameState::Complete(GPointer<GameState>::Of(&state), 0);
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
        const auto* host = network.GetPlayer(0);
        const auto state = host && !host->Playing ? network.GetValue(FlowChannel) : Bytes{};
        if (state.size() == 3 && state[0] == local.Level && state[1] == host->Load)
        {
            // The reliable request follows any objective changes on the same
            // tick. Reserve the retained copy for a missed or late load.
            const auto request = static_cast<Request>(state[2]);
            if (!fallback)
                fallback = now + 1000;
            if (request == Request::Quit || (now >= fallback && (request == Request::Complete || request == Request::Fail)))
                Apply(request);
        }
        else
            fallback = 0;
        if (pending == Request::None || game.Next || game.MissionState.Phase.Get() != &game.Failed)
            return;
        applying = true;
        foundry::Logger::Info("multiplayer: applying retry {}", static_cast<unsigned>(pending));
        if (pending == Request::Continue)
            Mission::Continue(GPointer<const char>());
        else
            Mission::Restart(GPointer<const char>());
        applying = false;
        pending = Request::None;
    }
}
