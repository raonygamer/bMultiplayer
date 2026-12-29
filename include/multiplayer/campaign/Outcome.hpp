#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/protocol/Mission.hpp>

namespace multiplayer::campaign
{
    class Scorecard;

    /// Replicates mission requests and lets the team outlive individual deaths.
    class MULTIPLAYER_API Outcome
    {
    public:
        /// @param service Party and player state.
        /// @param channel Ordered campaign stream.
        /// @param recovery Local player recovery.
        /// @param ledger Team results shared across the fade.
        Outcome(API& service, Events& channel, Life& recovery, Scorecard& ledger);

        /// @param hooks Startup registrations.
        /// @return True if all native mission transitions resolved.
        bool Install(foundry::HookGroup& hooks);

        /// @param event Authoritative transition for this load.
        void Apply(const Event& event);

        /// @param local Latest sample.
        /// @param game Mission owner.
        /// @param now Current session time in milliseconds.
        void Update(const Player& local, black::Game& game, std::uint64_t now);

    private:
        /// BKCO flow operation in the part byte.
        enum class Request : std::uint8_t
        {
            None = 0,                                     ///< No pending choice.
            Fail = 1,                                     ///< Enter the failed page.
            Complete = protocol::MissionResult::Complete, ///< Finish the mission.
            Continue = 16,                                ///< Return to the last checkpoint.
            Restart = 17,                                 ///< Reload from the start.
            Quit = 18,                                    ///< Return the whole party to the front end.
        };

        /// Sends the host back with the party or disconnects a departing guest.
        void Leave();

        /// @param request Authoritative action for the current mission.
        /// @param report Objective counters captured before the host leaves the world.
        /// @param stage Checkpoint selected on the host, or zero for legacy requests.
        void Apply(Request request, const protocol::MissionResult& report, std::uint8_t stage = 0);

        /// @param state Receiver of the native request.
        /// @param request Requested outcome.
        /// @return Whether to invoke the native handler locally.
        bool Allow(black::GameState& state, Request request);

        /// @param request Choice made on the host.
        void Send(Request request);

        API& network;                    ///< Party membership.
        Events& events;                  ///< Ordered transitions.
        Life& life;                      ///< Gates recoverable death.
        Scorecard& scores;               ///< Scores for this attempt.
        Request pending = Request::None; ///< Host's choice, possibly ahead of the guest's fade.
        std::uint8_t checkpoint = 0;     ///< Authoritative starting unit for a queued Continue.
        std::uint8_t load = 0;           ///< Local generation when queued.
        std::uint64_t fallback = 0;      ///< Allow ordered events to arrive ahead of a repeated outcome.
        bool applying = false;           ///< Reentry guard when calling the native.
    };
}
