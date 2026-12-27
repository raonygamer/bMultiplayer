#pragma once

#include <multiplayer/API.hpp>
#include <multiplayer/Export.hpp>

namespace multiplayer::session
{
    /// Server movement allowance. Only the authoritative mission and a new seat reset it.
    class MULTIPLAYER_API Movement
    {
    public:
        /// @param point Last position established by the server.
        /// @param now Server time in milliseconds.
        void Place(const Vector& point, std::uint64_t now) noexcept;

        /// @param point New reported feet, before movement reaches the game.
        /// @param now Monotonic server receipt time.
        /// @return Whether the displacement fits the accrued movement allowance.
        bool Step(const Vector& point, std::uint64_t now) noexcept;

        /// @return Whether a server position has been established.
        bool IsPlaced() const noexcept;

        /// @return Last server-approved feet.
        const Vector& GetPosition() const noexcept;

        /// @param a First set of feet.
        /// @param b Second set of feet.
        /// @param radius Maximum three-dimensional separation.
        /// @return Whether two positions are within the permitted regroup radius.
        static bool Near(const Vector& a, const Vector& b, float radius) noexcept;

    private:
        Vector position = {};      ///< Last accepted feet.
        float horizontal = 0;      ///< Remaining movement in the ground plane in metres.
        float vertical = 0;        ///< Separate allowance for steps and free fall.
        std::uint64_t updated = 0; ///< Last evaluated sample, including rejected ones.
        bool placed = false;       ///< Initialized for this attempt.
    };
}
