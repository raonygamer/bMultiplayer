#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/ArmPose.hpp>

namespace multiplayer::campaign
{
    /// Retains the planted foot while BLACK switches between directional gait clips.
    class MULTIPLAYER_API LegTrack
    {
    public:
        /// One leg in the soldier's model space, in skeletal order.
        struct Pose
        {
            Joint Hip;   ///< Root of the thigh.
            Joint Knee;  ///< Root of the shin.
            Joint Ankle; ///< Foot orientation and contact height.
            Joint Toe;   ///< Last joint of the boot.
        };

        /// @param leg Native pose, corrected only during discontinuous transitions.
        /// @param time World simulation time, in seconds.
        /// @param speed Character speed in metres per second.
        /// @return Whether the corrected joints should replace the original draw.
        bool Follow(Pose& leg, float time, float speed) noexcept;

    private:
        Pose previous;        ///< Last submitted leg.
        float sampled = -1.f; ///< Simulation time of the last pose.
    };
}
