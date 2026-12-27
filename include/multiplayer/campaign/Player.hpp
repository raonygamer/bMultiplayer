#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

/// BLACK state sampled through bFoundry.
namespace multiplayer::campaign
{
    /// Measures motion in the sender's simulation, independent of packet jitter.
    class MULTIPLAYER_API PlayerSampler
    {
    public:
        /// @return A snapshot without guest addresses, empty outside a live mission.
        /// @note World::Load marks resident levels with UnitSlot::Ready. Only read
        /// the character while that level is the active mission.
        Player Sample() noexcept;

        /// Reconcile the local controller after an implausible step.
        /// @param position Accepted feet from the server in the current unit.
        /// @param local Last sample for the current player.
        void Correct(const Vector& position, Player& local);

        /// @return The game's logical actions on its assigned controller, including desktop bindings.
        static std::uint16_t Actions() noexcept;

    private:
        Player previous = {}; ///< Prior position and mission epoch.
        float time = 0;       ///< Level clock at the previous sample.
    };
}
