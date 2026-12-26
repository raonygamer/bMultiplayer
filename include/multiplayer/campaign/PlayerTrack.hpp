#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/ArmPose.hpp>

/// Presentation of remote players between incoming network samples.
namespace multiplayer::campaign
{
    /// Body and camera evaluated at the same instant.
    struct MULTIPLAYER_API PlayerFrame
    {
        Joint View;         ///< Orientation and eye of the remote camera.
        Vector Feet{};      ///< Base of the collision capsule.
        Vector Direction{}; ///< Unit horizontal movement direction.
        float Speed = 0;    ///< Metres per second of travel.
        float Yaw = 0;      ///< Facing angle in degrees.
        float Pitch = 0;    ///< Vertical aim in degrees.

        /// @return Speed for selecting the native blend at this angle of travel.
        float GaitSpeed() const noexcept;
    };

    /// A bounded, one-sample blend for rendering and locomotion. Gameplay still uses authoritative snapshots.
    class MULTIPLAYER_API PlayerTrack
    {
    public:
        /// @param player Most recent session sample.
        /// @param arrival Local receive timestamp in milliseconds.
        /// @param now Local render timestamp in milliseconds.
        /// @param participant Session identity to distinguish reused slots.
        void Update(const Player& player, std::uint64_t arrival, std::uint64_t now, std::uint32_t participant) noexcept;

        /// @return The most recent interpolated pose.
        const PlayerFrame& GetFrame() const noexcept
        {
            return frame;
        }

    private:
        PlayerFrame frame;          ///< Pose evaluated for the current title tick.
        PlayerFrame from;           ///< Initial pose, kept until the next packet.
        PlayerFrame to;             ///< Most recent network target.
        std::uint64_t sampled = 0;  ///< Previous local gait tick.
        std::uint64_t received = 0; ///< Local arrival time of the target.
        std::uint32_t identity = 0; ///< Source session ID.
        std::uint8_t load = 0;      ///< Current load generation.
        std::uint8_t unit = 0;      ///< Current unit.
        std::uint8_t duration = 0;  ///< Interpolation period in milliseconds.
    };
}
