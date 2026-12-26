#pragma once

#include <multiplayer/Export.hpp>

#include <cstddef>
#include <multiplayer/API.hpp>

namespace multiplayer::campaign
{
    /// One pellet after BLACK applies spread.
    struct Pellet
    {
        std::array<float, 4> Origin;    ///< World point.
        std::array<float, 4> Direction; ///< Unit ray.
    };

    /// BKCO trigger event without the reliable stream's serial.
    struct MULTIPLAYER_API Shot
    {
        std::uint32_t Time;                ///< Sender's monotonic clock.
        std::uint8_t Level;                ///< Mission resource.
        std::uint8_t Type;                 ///< Index checked against Name.
        std::uint8_t Flags;                ///< Suppressed and scoped.
        std::uint8_t Count;                ///< Number of populated pellets.
        std::array<std::uint32_t, 2> Name; ///< Weapon key in the local database.
        float Range;                       ///< Remaining travel.
        float Speed;                       ///< Projectile speed before mod adjustments.
        std::uint8_t Mode;                 ///< Native launch flags.
        std::uint8_t Load;                 ///< Shooter epoch.
        std::uint8_t Target;               ///< Receiver epoch.
        std::uint8_t Revision;             ///< Extension marker for load stamps.
        std::array<Pellet, 16> Pellets;    ///< One trigger pull.

        /// @param length Received byte count.
        /// @param player Most recent shooter sample.
        /// @param local Current world.
        /// @return True for current, spatially plausible shots only.
        bool Matches(std::size_t length, const Player& player, const Player& local) const noexcept;
    };

    static_assert(sizeof(Shot) == 540 && offsetof(Shot, Pellets) == 28);
}
