#include <multiplayer/campaign/Outcome.hpp>

#include <foundry/Logger.hpp>

namespace multiplayer::campaign
{
    using namespace black;

    Outcome::Outcome(API& service, Events& channel, Life& recovery) :
        network(service),
        events(channel),
        life(recovery)
    {
    }

    bool Outcome::Install(foundry::HookGroup& hooks)
    {
        if (!GameState::Fail || !GameState::Complete || !Mission::Continue || !Mission::Restart)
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
        return true;
    }

    void Outcome::Send(Request request)
    {
        const auto room = network.GetRoom();
        if (applying || room.Mode != Role::Host || room.Members == 1)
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
        auto* game = Game::Get();
        if (!game || !game->IsInMission() || event.Actor() != 0 || network.GetRoom().Mode != Role::Guest)
            return;
        const auto request = static_cast<Request>(event.Data[7]);
        if (request == Request::Continue || request == Request::Restart)
        {
            pending = request;
            return;
        }
        auto& state = game->MissionState;
        if ((request != Request::Fail && request != Request::Complete) || (state.Flags & 3) || state.Phase.Get() == &game->Failed || state.Phase.Get() == &game->Ending)
            return;
        applying = true;
        if (request == Request::Fail)
            GameState::Fail(GPointer<GameState>::Of(&state), 0);
        else
            GameState::Complete(GPointer<GameState>::Of(&state), 0);
        applying = false;
        foundry::Logger::Info("multiplayer: applied mission request {}", event.Data[7]);
    }

    void Outcome::Update(const Player& local, Game& game)
    {
        if (local.Load != load || network.GetRoom().Mode != Role::Guest)
        {
            pending = Request::None;
            load = local.Load;
        }
        if (pending == Request::None || game.Next || !game.IsInMission() || game.MissionState.Phase.Get() != &game.Failed)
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
