#pragma once

#include <multiplayer/Export.hpp>

#include <nlohmann/json_fwd.hpp>

#include <cstdint>
#include <vector>

namespace multiplayer::campaign
{
    /// How a new dedicated mission is authorized.
    enum class StartMode
    {
        Manual,    ///< Wait for the console or a current operator.
        Automatic, ///< Run the queued mission when a player is present.
    };

    /// Action after every living player has fallen.
    enum class WipeMode
    {
        Checkpoint, ///< Let BLACK restore the checkpoint or start at stage one.
        Restart,    ///< Start again from the beginning.
        Manual,     ///< Leave the decision to an operator.
    };

    /// How to select the next dedicated mission.
    enum class VictoryMode
    {
        Campaign, ///< Follow the retail selector and stop after its final entry.
        Repeat,   ///< Keep the current resource.
        Manual,   ///< Remain in the lobby after the results.
        Playlist, ///< Cycle through the operator's list in order.
    };

    /// Simulation policy while the last player is disconnected.
    enum class EmptyMode
    {
        Pause, ///< Preserve the world until another player arrives.
        Grace, ///< Hold the world until a deadline, then unload.
        Reset, ///< Unload immediately.
        Run,   ///< Continue simulating.
    };

    /// Local policy owned by the dedicated process.
    struct MULTIPLAYER_API ServerPolicy
    {
        std::uint8_t Level = 0;                      ///< Initial disc resource.
        std::uint8_t Difficulty = 0;                 ///< Retail difficulty.
        StartMode Start = StartMode::Manual;         ///< New launches require an operator by default.
        WipeMode Wipe = WipeMode::Checkpoint;        ///< Failure handling.
        VictoryMode Victory = VictoryMode::Campaign; ///< Mission selection after results.
        EmptyMode Empty = EmptyMode::Pause;          ///< Empty-room handling.
        std::uint32_t GraceSeconds = 0;              ///< Required for a timed reset.
        std::vector<std::uint8_t> Playlist;          ///< Ordered disc resources, including deliberate repeats.

        /// @param settings Dedicated session configuration.
        /// @return Validated policy. Invalid options throw before a listener opens.
        static ServerPolicy Parse(const nlohmann::json& settings);
    };
}
