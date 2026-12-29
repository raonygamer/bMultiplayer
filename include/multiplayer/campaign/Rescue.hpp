#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

namespace multiplayer::campaign
{
    /// Result of holding Interact next to a downed participant.
    class MULTIPLAYER_API Rescue
    {
    public:
        static constexpr std::uint64_t Duration = 2500; ///< Hold time in milliseconds.
        static constexpr std::uint64_t Freshness = 300; ///< Do not count stale input over a network gap.

        /// @param body Downed participant.
        /// @param helper Potential rescuer.
        /// @return True within reach in the same loaded area.
        static bool InReach(const Player& body, const Player& helper) noexcept;

        /// Advances the hold, resetting it on a change of occupant or interruption.
        /// @param participant Session ID, zero if no one is helping.
        /// @param now Monotonic milliseconds.
        /// @return True once the same rescuer has held Interact long enough.
        bool Step(std::uint32_t participant, std::uint64_t now) noexcept;

        /// @return Fraction of the current uninterrupted hold.
        float Progress() const noexcept;

    private:
        std::uint32_t partner = 0; ///< Current rescuer.
        std::uint64_t started = 0; ///< First held sample.
        std::uint64_t last = 0;    ///< Last held sample.
    };
}
