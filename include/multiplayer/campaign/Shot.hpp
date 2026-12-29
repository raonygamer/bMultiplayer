#pragma once

#include <multiplayer/Export.hpp>

#include <cstddef>
#include <multiplayer/API.hpp>
#include <random>

namespace multiplayer::campaign
{
    /// One pellet after BLACK applies spread.
    struct MULTIPLAYER_API Pellet
    {
        std::array<float, 4> Origin;    ///< World point.
        std::array<float, 4> Direction; ///< Unit ray.

        /// @param view Server eye and orientation.
        /// @param spread Width of the native dispersion cone.
        /// @param random Server dispersion generator.
        /// @return Whether the calculated ray is finite and normalized.
        bool Aim(const ViewFrame& view, float spread, std::minstd_rand& random) noexcept;
    };

    /// Per-shooter simulation clock. Idle time cannot accumulate a burst.
    class MULTIPLAYER_API FireCadence
    {
    public:
        /// @param participant Current owner assigned by the server.
        /// @param now Server simulation time in milliseconds.
        /// @return Whether an edge can be consumed on this step.
        bool Ready(std::uint32_t participant, std::uint64_t now) const noexcept;

        /// @param participant Current owner assigned by the server.
        /// @param now Monotonic server time in milliseconds.
        /// @param interval Seconds between shots from the server weapon database.
        /// @return Whether this shot fits the available firing time.
        bool Accept(std::uint32_t participant, std::uint64_t now, float interval) noexcept;

    private:
        std::uint32_t owner = 0; ///< Independent of changes to the client's reported load or readiness.
        double next = 0;         ///< Earliest scheduled shot in milliseconds.
    };

    /// One trigger pull with its actor and both load generations.
    struct MULTIPLAYER_API Shot
    {
        std::uint32_t Participant;         ///< Incarnation of the shooter.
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
        std::uint8_t Shooter;              ///< Source seat verified by the authority.
        std::array<Pellet, 16> Pellets;    ///< One trigger pull.

        /// @param pool Server weapon's ammunition category.
        /// @param mode Server weapon's native fire type.
        /// @param range Maximum range of the server weapon.
        /// @param suppressed Suppressor validated by the authority.
        /// @note BLACK selects speed from AmmoKind at 0x1DC052 and the second launch bit at 0x1DBDAB.
        void SetBallistics(unsigned pool, unsigned mode, float range, bool suppressed) noexcept;

        /// @param view Authoritative eye and orthonormal aim frame.
        /// @param count Server weapon's pellet count.
        /// @param spread Current cone width, including heat.
        /// @param random Server-owned spread generator.
        /// @return Whether all rays could be built from this frame.
        /// @note USA 0x1CF0A9–0x1CF29E offsets each transverse axis by an independent squared draw.
        bool Scatter(const ViewFrame& view, unsigned count, float spread, std::minstd_rand& random) noexcept;

        /// @param length Received byte count.
        /// @param player Most recent shooter sample.
        /// @param local Current world.
        /// @return True for current, spatially plausible shots only.
        bool Matches(std::size_t length, const Player& player, const Player& local) const noexcept;
    };

    static_assert(sizeof(Shot) == 540 && offsetof(Shot, Pellets) == 28);
}
