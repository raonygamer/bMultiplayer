#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/FollowCamera.hpp>
#include <multiplayer/campaign/Sightline.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Camera.hpp>
#include <foundry/interface/HUDPlacement.hpp>

#include <optional>

namespace multiplayer::campaign
{
    class Actors;

    /// Follows a living teammate through BLACK's world camera while the local player is down.
    class MULTIPLAYER_API Spectator
    {
    public:
        /// @param characters Body and view for each surviving player.
        /// @param cover Shared title-thread world queries.
        Spectator(const Actors& characters, Sightline& cover) noexcept;

        /// @param hooks Startup registrations, retained until shutdown.
        /// @return Whether the camera and viewmodel draws are available.
        bool Install(foundry::HookGroup& hooks);

        /// @param network Lobby data on the title thread.
        /// @param world Active level and collision geometry.
        /// @param local Current player.
        /// @param now Monotonic milliseconds.
        /// @param controls Whether the spectator may act on button edges.
        void Update(API& network, black::World& world, const Player& local, std::uint64_t now, bool controls);

        /// Returns the camera and the HUD to the game.
        void Stop() noexcept;

        /// @return Followed participant or Unassigned.
        std::uint8_t Target() const noexcept;

        /// @return User's view selection.
        const FollowCamera& Camera() const noexcept
        {
            return camera;
        }

        /// @return Actual listener axes and position while following, null during normal play.
        const ViewFrame* GetView() const noexcept
        {
            return target < Capacity ? &view : nullptr;
        }

        /// @return Whether cycling through players can select another living teammate.
        bool CanSwitch() const noexcept
        {
            return multiple;
        }

    private:
        /// @param frame World camera to place.
        void Place(black::CameraFrame& frame) const noexcept;

        const Actors& actors;                                     ///< Interpolated presentation used by the body.
        Sightline& sight;                                         ///< Shared world collision probe.
        FollowCamera camera;                                      ///< View selection and obstruction response.
        ViewFrame view{};                                         ///< Current camera in world space.
        Vector pivot{};                                           ///< Previous head position before moving onto the shoulder.
        std::optional<foundry::interface::HUDSuppression> hidden; ///< Hide the fallen player's gauges until revival.
        std::uint64_t last = 0;                                   ///< Last interpolation timestamp.
        std::uint32_t member = 0;                                 ///< Identity of the previous subject.
        std::uint16_t held = 0;                                   ///< Previous spectator selection controls.
        std::uint8_t target = Unassigned;                         ///< Followed participant.
        bool multiple = false;                                    ///< At least two valid subjects.
        bool enabled = false;                                     ///< The previous frame had focus and no menu.
    };
}
