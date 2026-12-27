#pragma once

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/session/Session.hpp>

namespace multiplayer::campaign
{
    /// Owns remote spawn and control decisions on the simulation thread.
    class Simulation
    {
    public:
        /// @param network Admitted seats and current pad input.
        /// @param actors Native characters, each with its own controller and collider.
        /// @param supplies Server-owned equipment balances.
        /// @param life Landing checks and server delay.
        Simulation(session::Session& network, const Actors& actors, Armory& supplies, Life& life) noexcept;

        /// @param local Current mission on the host.
        /// @param now Monotonic milliseconds for retrying obstructed landings.
        void Update(const Player& local, std::uint64_t now);

    private:
        /// @param world Active mission.
        /// @param slot Seat entering the world.
        /// @param helper Required rescuer, or Unassigned to find a living teammate.
        /// @return Whether an unobstructed spawn was found.
        bool Spawn(black::World& world, std::uint8_t slot, std::uint8_t helper);

        /// @param slot Admitted guest.
        /// @param prior Last server observation, never the guest prediction.
        /// @param body Native body at the end of the previous physics step.
        /// @param enabled World is accepting movement and weapon input.
        void Drive(std::uint8_t slot, const Player& prior, const black::Character* body, bool enabled);

        session::Session& network;                             ///< Server inputs and observations.
        const Actors& actors;                                  ///< Bodies owned by the mission.
        Armory& supplies;                                      ///< Inventory authority.
        Life& life;                                            ///< Landing policy shared with the host player.
        std::array<RegroupHold, Capacity> regroup = {};        ///< Server timers, reset on a new admission.
        std::array<std::uint32_t, Capacity> participants = {}; ///< Identity that owns the current hold.
        std::array<std::uint64_t, Capacity> retry = {};        ///< Bound blocked landing traces.
    };
}
