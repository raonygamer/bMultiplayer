#pragma once

#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Life.hpp>

namespace multiplayer::campaign
{
    /// Replicates mission requests and lets the team outlive individual deaths.
    class Outcome
    {
    public:
        /// @param service Party and player state.
        /// @param channel Ordered campaign stream.
        /// @param recovery Local player recovery.
        Outcome(API& service, Events& channel, Life& recovery);

        /// @param hooks Startup registrations.
        /// @return True if all native mission transitions resolved.
        bool Install(foundry::HookGroup& hooks);

        /// @param event Authoritative transition for this load.
        void Apply(const Event& event);

        /// @param local Latest sample.
        /// @param game Mission owner.
        void Update(const Player& local, black::Game& game);

    private:
        /// BKCO flow operation in the part byte.
        enum class Request : std::uint8_t
        {
            None = 0,      ///< No pending choice.
            Fail = 1,      ///< Enter the failed page.
            Complete = 2,  ///< Finish the mission.
            Continue = 16, ///< Return to the last checkpoint.
            Restart = 17,  ///< Reload from the start.
        };

        /// @param state Receiver of the native request.
        /// @param request Requested outcome.
        /// @return Whether to invoke the native handler locally.
        bool Allow(black::GameState& state, Request request);

        /// @param request Choice made on the host.
        void Send(Request request);

        API& network;                    ///< Party membership.
        Events& events;                  ///< Ordered transitions.
        Life& life;                      ///< Gates recoverable death.
        Request pending = Request::None; ///< Host's choice, possibly ahead of the guest's fade.
        std::uint8_t load = 0;           ///< Local generation when queued.
        bool applying = false;           ///< Reentry guard when calling the native.
    };
}
