#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/protocol/Mission.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Game.hpp>

namespace multiplayer::campaign
{
    /// Keeps mission progress and unique collection identities across streaming unit boundaries.
    class MULTIPLAYER_API Objectives
    {
    public:
        /// @param service Active lobby.
        /// @param channel Ordered campaign events.
        Objectives(API& service, Events& channel);

        /// @param hooks Registration group owned by bFoundry.
        /// @return Whether all objective and pickup functions resolved.
        bool Install(foundry::HookGroup& hooks);

        /// @param local Sample to mark with the current catch-up phase before transmission.
        void Prepare(Player& local);

        /// @param local Current campaign sample.
        /// @param world Loaded title world.
        /// @param now Monotonic milliseconds.
        /// @return True once this participant has a baseline and can consume world events.
        bool Update(const Player& local, black::World& world, std::uint64_t now);

        /// @param event An action confirmed by the server.
        /// @param world Loaded title world.
        void Apply(const Event& event, black::World& world);

        /// Applies the host's clear flag and totals before BLACK opens its results.
        ///
        /// @param report Final counts for this mission.
        static void Finish(const protocol::MissionReport& report);

    private:
        /// One pending transfer per lobby incarnation and pair of loads.
        struct Transfer
        {
            std::uint32_t Participant = 0; ///< Occupant of this slot.
            std::uint8_t Load = 0;         ///< Occupant's mission generation.
            std::uint64_t Retry = 0;       ///< Earliest time to repeat an unaccepted baseline.
            std::size_t Next = 0;          ///< First change outside the accepted baseline and reliable stream.
        };

        /// @param slot Destination guest.
        /// @param local Authoritative mission sample.
        /// @param world Loaded mission.
        /// @param scores Current mission counts.
        /// @param now Monotonic milliseconds.
        void Replicate(std::uint8_t slot, const Player& local, const black::World& world, const black::MissionStatistics& scores, std::uint64_t now);

        /// @param action Native script event.
        /// @return True if the native action must be suppressed.
        bool Collect(const black::ObjectiveAction& action);

        /// Test remote contacts against the server's live scripted pickups.
        /// @param local Server's current level and unit.
        void CheckContacts(const Player& local);

        /// @param world Loaded world to snapshot.
        /// @param scores Current mission totals.
        /// @return Encoded baseline.
        std::vector<std::uint8_t> Capture(const black::World& world, const black::MissionStatistics& scores);

        /// @param data Complete untrusted snapshot.
        /// @param world Receiving world.
        /// @param scores Receiving mission counters.
        /// @return Whether all rows matched and the transaction committed.
        bool Restore(Bytes data, black::World& world, black::MissionStatistics& scores);

        /// Retires collected items after a transfer or streaming change.
        void Hide();

        API& network;                                   ///< Session transport.
        Events& events;                                 ///< Campaign delivery.
        protocol::Mission state;                        ///< Persistent action and pickup sets.
        std::vector<Event> changes;                     ///< One record per unique action in this attempt.
        std::array<Transfer, Capacity> recipients = {}; ///< Pending guest baselines.
        std::uint64_t pickup = 0;                       ///< Pickup whose links are running.
        std::uint32_t owner = 0;                        ///< Current host incarnation.
        std::uint8_t generation = 0;                    ///< Local mission load.
        std::uint8_t hostLoad = 0;                      ///< Authoritative generation.
        std::uint8_t unit = 0;                          ///< Most recently reconciled unit.
        bool awaiting = false;                          ///< Guest must install its baseline first.
        bool dirty = false;                             ///< New pickup data needs reconciliation.
    };
}
