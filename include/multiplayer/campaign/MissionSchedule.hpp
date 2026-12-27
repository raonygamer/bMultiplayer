#pragma once

#include <multiplayer/campaign/ServerPolicy.hpp>

#include <optional>
#include <span>

namespace multiplayer::campaign
{
    /// Action for the native clock when membership changes.
    enum class Occupancy
    {
        Run,   ///< Let the world advance.
        Pause, ///< Preserve the current attempt.
        Reset, ///< Return to the room.
    };

    /// Owns the mission queue independently of native loading and results frames.
    class MULTIPLAYER_API MissionSchedule
    {
    public:
        /// @param configuration Validated dedicated settings.
        explicit MissionSchedule(ServerPolicy configuration);

        /// @return Selected resource, including while waiting for a manual start.
        std::uint8_t GetLevel() const noexcept
        {
            return level;
        }

        /// @return Difficulty for the next attempt.
        std::uint8_t GetDifficulty() const noexcept
        {
            return difficulty;
        }

        /// @return Action after all players fall.
        WipeMode GetWipeMode() const noexcept
        {
            return policy.Wipe;
        }

        /// @return Whether a player joining the room can start the selected mission.
        bool IsQueued() const noexcept
        {
            return queued;
        }

        /// @param resource Optional replacement for the selected mission.
        /// @param mode Optional replacement for the current difficulty.
        /// @return False on an invalid choice. A valid selection authorizes one start.
        bool Select(std::optional<unsigned> resource = {}, std::optional<unsigned> mode = {}) noexcept;

        /// Consume a launch, removing timers left by the previous attempt.
        void Started() noexcept;
        /// Return to the configured start policy after an empty reset.
        void Reset() noexcept;
        /// @param order Resource IDs in the title's own mission selector order.
        /// @note BLACK's disc IDs skip two and do not follow the campaign sequence (0x288648).
        void Won(std::span<const std::uint8_t> order) noexcept;
        /// @param occupied Whether any human remains in the session.
        /// @param now Monotonic milliseconds.
        /// @return Required action for an active attempt.
        Occupancy Observe(bool occupied, std::uint64_t now) noexcept;

    private:
        ServerPolicy policy;                     ///< Operator preferences for this process.
        std::size_t cursor = 0;                  ///< Playlist position, preserving repeated entries.
        std::uint8_t level;                      ///< Pending or active resource.
        std::uint8_t difficulty;                 ///< Active difficulty selection.
        bool queued;                             ///< Permission for one start once occupied and ready.
        std::optional<std::uint64_t> emptySince; ///< First tick with no remaining humans.
    };
}
