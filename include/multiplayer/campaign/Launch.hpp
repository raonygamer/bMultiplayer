#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <cstddef>
#include <random>

namespace multiplayer::campaign
{
    /// Extension of the reliable world record for thrown and fired projectiles.
    struct MULTIPLAYER_API Launch
    {
        /// Projectile class used in a BKCO launch.
        enum class Kind : std::uint8_t
        {
            Launcher, ///< Grenade launcher.
            Rocket,   ///< RPG.
            Hand,     ///< Thrown grenade.
        };

        Kind Type;                                     ///< Native spawn path.
        std::uint8_t Side;                             ///< Player or host-controlled AI.
        std::uint16_t Age;                             ///< Milliseconds spent in transit queues.
        std::array<std::uint32_t, 2> Effect;           ///< Rocket trail key or grenade flag.
        std::array<std::array<float, 4>, 4> Transform; ///< Local axes and origin.
        std::array<float, 4> Velocity;                 ///< Initial velocity.

        /// @param key Name key from the server weapon database.
        /// @return Whether this weapon can fire this type of projectile.
        bool Supports(std::uint64_t key) const noexcept;

        /// @param view Server eye and look at the trigger edge.
        /// @param action Requested throw, primary launch or secondary fire.
        /// @param key Name of the equipped weapon.
        /// @param speed Initial speed from the selected native fire mode.
        /// @param trail Native particle key for rockets.
        /// @param random Server dispersion generator.
        /// @return True for a physically valid launch using the requested firing mechanism.
        bool Aim(const ViewFrame& view, protocol::Action action, std::uint64_t key, float speed, std::uint64_t trail, std::minstd_rand& random) noexcept;

        /// @param shooter Snapshot of the originating player.
        /// @param actor Original network slot, zero for the host.
        /// @return True for a fresh launch at a plausible position by an authorized actor.
        bool Matches(const Player& shooter, std::uint8_t actor) const noexcept;
    };

    static_assert(sizeof(Launch) == 92 && offsetof(Launch, Transform) == 12 && offsetof(Launch, Velocity) == 76);
}
