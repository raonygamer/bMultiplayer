#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Camera.hpp>

namespace multiplayer::campaign
{
    /// Follows a living teammate through BLACK's world camera while the local player is down.
    class MULTIPLAYER_API Spectator
    {
    public:
        /// @param hooks Startup registrations, retained until shutdown.
        /// @return Whether the camera and viewmodel draws are available.
        bool Install(foundry::HookGroup& hooks);

        /// @param network Lobby data on the title thread.
        /// @param local Current player.
        /// @param now Monotonic milliseconds.
        void Update(API& network, const Player& local, std::uint64_t now);

        /// Returns the camera to the game.
        void Stop() noexcept;

        /// @return Followed participant or Unassigned.
        std::uint8_t Target() const noexcept;

    private:
        /// @param frame World camera to place.
        void Place(black::CameraFrame& frame) const noexcept;

        std::array<Vector, 4> view = {};  ///< Orthonormal camera axes and eye position.
        std::uint64_t last = 0;           ///< Last interpolation timestamp.
        std::uint16_t held = 0;           ///< Previous spectator selection controls.
        std::uint8_t target = Unassigned; ///< Followed participant.
    };
}
