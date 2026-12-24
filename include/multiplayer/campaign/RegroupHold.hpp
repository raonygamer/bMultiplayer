#pragma once

#include <cstdint>

namespace multiplayer::campaign
{
    /// One sustained hold requests a single regroup. Releasing early cancels it.
    class RegroupHold
    {
    public:
        /// @param binding Assigned keyboard or controller action.
        /// @param sticks Both physical stick switches are down.
        /// @param now Monotonic milliseconds.
        /// @return True only on reaching the threshold.
        bool Step(bool binding, bool sticks, std::uint64_t now) noexcept
        {
            if (!binding && !sticks)
            {
                *this = {};
                return false;
            }
            if (triggered)
                return false;
            if ((!key || !binding) && (!chord || !sticks))
            {
                key = binding;
                chord = sticks;
                start = now;
            }
            key &= binding;
            chord &= sticks;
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
        bool key = false;                               ///< Assigned binding is still down.
        bool chord = false;                             ///< Both stick switches are still down.
        bool triggered = false;                         ///< Wait for release before another request.
    };
}
