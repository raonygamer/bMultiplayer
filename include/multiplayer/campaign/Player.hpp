#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/session/Prediction.hpp>

#include <foundry/GPointer.hpp>

/// BLACK state sampled through bFoundry.
namespace multiplayer::campaign
{
    /// Measures motion in the sender's simulation, independent of packet jitter.
    class MULTIPLAYER_API PlayerSampler
    {
    public:
        /// Releases the reusable controller correction argument.
        ~PlayerSampler();

        /// @return A snapshot without guest addresses, empty outside a live mission.
        /// @note World::Load marks resident levels with UnitSlot::Ready. Only read
        /// the character while that level is the active mission.
        Player Sample() noexcept;

        /// @param local Last locally rendered pose.
        /// @param blocked A menu or a host pause owns the inputs.
        /// @return Pad intent without any predicted world state.
        static protocol::Controls Input(const Player& local, bool blocked) noexcept;

        /// @param step Placement or relative error computed at the acknowledged frame.
        /// @param local Last sample for the current player.
        /// @return True if the controller was ready and the change was applied.
        bool Correct(const session::Correction& step, Player& local);

        /// @return The game's logical actions on its assigned controller, including desktop bindings.
        static std::uint16_t Actions() noexcept;

    private:
        foundry::GPointer<void> allocation; ///< Reused title heap block for an aligned position.
        Player previous = {};               ///< Prior position and mission epoch.
        float time = 0;                     ///< Level clock at the previous sample.
    };
}
