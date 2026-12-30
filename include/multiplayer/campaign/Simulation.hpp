#pragma once

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/campaign/Locomotion.hpp>
#include <multiplayer/session/Session.hpp>

#include <foundry/game/PlayerBody.hpp>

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
        /// @param travel Server-observed crossings and arrivals.
        Simulation(session::Session& network, const Actors& actors, Armory& supplies, Life& life, Travel& travel) noexcept;

        /// @param local Current mission on the host.
        /// @param now Monotonic milliseconds for retrying obstructed landings.
        void Update(const Player& local, std::uint64_t now);

    private:
        /// State that may never outlive its seat's current occupant.
        struct Controller
        {
            foundry::game::PlayerBody Binding; ///< Last native character announced for this admission.
            Locomotion Movement;               ///< Local velocity for this body and placement.
            RegroupHold Regroup;               ///< Server hold, including the release latch.
            Vector Landing = {};               ///< Feet before the native solver settles a spawn.
            std::uint64_t Retry = 0;           ///< Earliest retry for a blocked landing.
            std::uint64_t SettleUntil = 0;     ///< Deadline for resolving simultaneous landings.
            std::uint32_t Participant = 0;     ///< Admitted human.
            std::uint32_t Placement = 0;       ///< Spawn or regroup being settled.
            std::uint8_t Unit = 0;             ///< Never carry a landing through a transition.
        };

        /// @param world Active mission.
        /// @param slot Seat settling after deployment.
        /// @param player Authoritative body.
        /// @param now Server time in milliseconds.
        void Settle(black::World& world, std::uint8_t slot, const Player& player, std::uint64_t now);

        /// @param world Active mission.
        /// @param slot Seat entering the world.
        /// @param helper Required rescuer, or Unassigned to find a living teammate.
        /// @return Whether an unobstructed spawn was found.
        bool Spawn(black::World& world, std::uint8_t slot, std::uint8_t helper);

        /// Announce a new character or withdraw the previous assignment on the simulation thread.
        ///
        /// @param slot Direct guest connection.
        /// @param body Current simulated character, or null when unavailable.
        void Bind(std::uint8_t slot, const black::Character* body);

        /// @param slot Admitted guest.
        /// @param prior Last server observation, never the guest prediction.
        /// @param body Native body at the end of the previous physics step.
        /// @param enabled World is accepting movement and weapon input.
        /// @param delta Server simulation time in seconds.
        void Drive(std::uint8_t slot, const Player& prior, const black::Character* body, bool enabled, float delta);

        /// Server-only landing history. Never derived from a guest's prediction.
        struct Departure
        {
            Vector Feet = {};           ///< Last simulated position.
            float Yaw = 0;              ///< Last accepted heading.
            std::uint32_t MemberID = 0; ///< First admission for the player.
            std::uint8_t Unit = 0;      ///< Old units cannot be reentered.
        };

        std::array<Departure, Member::Limit> departures = {}; ///< Current mission only.
        std::uint32_t authority = 0;                          ///< Hosting incarnation.
        std::uint8_t load = 0;                                ///< Host attempt generation.
        session::Session& network;                            ///< Server inputs and observations.
        const Actors& actors;                                 ///< Bodies owned by the mission.
        Armory& supplies;                                     ///< Inventory authority.
        Travel& travel;                                       ///< Squad gates that may already be active at a new landing.
        Life& life;                                           ///< Landing policy shared with the host player.
        std::array<Controller, Capacity> controllers = {};    ///< Controls and pending landings by server route.
    };
}
