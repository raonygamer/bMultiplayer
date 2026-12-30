#pragma once

#include <multiplayer/campaign/WeaponClips.hpp>

namespace multiplayer::campaign
{
    /// Contacts on a world weapon. The soldier has one weighted joint per glove.
    struct MULTIPLAYER_API WeaponHold
    {
        Vector Socket;       ///< Weapon origin from the midpoint of the shoulders in the ready pose.
        Vector Sight;        ///< Same origin when sighted.
        Vector Wrist;        ///< Support wrist in the world mesh's local coordinates.
        bool Stowed = false; ///< The view model parks the unused support hand outside the frustum.

        static constexpr Vector Trigger{ -.024f, -.096f, -.069f }; ///< Firing wrist relative to the socket.

        /// @param key World weapon model key.
        /// @return Contacts in metres, including a neutral rifle grip for unknown meshes.
        static WeaponHold For(std::uint64_t key) noexcept;

        /// @param arms Pose in view space with resting barrel tilt removed.
        /// @param rest Unmodified first frame of the source gun.
        /// @return Trigger wrist position in the shoulders' frame with the barrel's animated axes.
        Joint Place(const ArmPose& arms, const ClipPose& rest) const noexcept;

        /// @param gun Animated barrel at the solved firing wrist.
        /// @param arms Pose relative to the first-person camera.
        /// @param rest Bind pose in first-person space.
        /// @return Contact on the simplified world mesh, following the live hand in all three axes.
        Vector Grip(const Joint& gun, const ArmPose& arms, const ClipPose& rest) const noexcept;
    };
}
