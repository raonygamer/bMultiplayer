#pragma once

#include <multiplayer/API.hpp>

#include <cmath>

namespace multiplayer::campaign
{
    /// Contact tests use a recent server observation and a resident item's own position.
    struct Contact
    {
        /// @param player Remote sample associated with the current occupant.
        /// @param local Server's active mission.
        /// @param age Milliseconds since the most recent accepted sample.
        /// @return Whether this human can currently collect a pickup in this unit.
        static bool Eligible(const Player& player, const Player& local, std::uint64_t age) noexcept
        {
            return age <= 250 && player.Ready && player.InMission && player.Playing && !player.Joining && !player.Down &&
                   player.Level == local.Level && player.Difficulty == local.Difficulty && player.Unit == local.Unit;
        }

        /// @note USA 0x1EAD41 compares squared horizontal distance with 1.5625.
        ///       Limit vertical separation in both directions for remote samples.
        /// @param feet Server's current location for the collector.
        /// @param position Pickup centre, with the homogeneous lane ignored.
        /// @return Whether the pickup lies inside the collector's reach.
        static bool Touches(const Vector& feet, const std::array<float, 4>& position) noexcept
        {
            const auto x = feet[0] - position[0];
            const auto z = feet[2] - position[2];
            return x * x + z * z <= 1.5625f && std::abs(feet[1] - position[1]) <= 1.8f;
        }
    };
}
