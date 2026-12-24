#pragma once

#include <cstdint>

namespace multiplayer::campaign
{
    /// One sustained hold requests a single regroup. Releasing early cancels it.
    class RegroupHold
    {
    public:
        /// @param desktop Assigned desktop combination.
        /// @param controller Assigned controller combination or gesture.
        /// @param now Monotonic milliseconds.
        /// @return True only on reaching the threshold.
        bool Step(bool desktop, bool controller, std::uint64_t now) noexcept
        {
            if (!desktop && !controller)
            {
                *this = {};
                return false;
            }
            if (triggered)
                return false;
            if ((!key || !desktop) && (!chord || !controller))
            {
                key = desktop;
                chord = controller;
                start = now;
            }
            key &= desktop;
            chord &= controller;
            elapsed = now - start;
            triggered = elapsed >= Duration;
            return triggered;
        }

        /// @return Visible hold fraction, zero after activation.
        float Progress() const noexcept
        {
            return triggered ? 0.f : static_cast<float>(elapsed) / Duration;
        }

    private:
        static constexpr std::uint64_t Duration = 1000; ///< Milliseconds to hold.
        std::uint64_t start = 0;                        ///< Start of this hold.
        std::uint64_t elapsed = 0;                      ///< Milliseconds held.
        bool key = false;                               ///< Desktop assignment is still down.
        bool chord = false;                             ///< Controller assignment is still down.
        bool triggered = false;                         ///< Wait for release before another request.
    };
}
