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

    /// A short queue of server poses for a single remote player. Only the displayed
    /// body, gaze and gait follow this timeline. Actions use the latest game state.
    class MULTIPLAYER_API PlayerTrack
    {
    public:
        /// @param player Most recent server sample.
        /// @param arrival Local receive timestamp in milliseconds.
        /// @param now Local render timestamp in milliseconds.
        /// @param participant Session identity to distinguish reused slots.
        void Update(const Player& player, std::uint64_t arrival, std::uint64_t now, std::uint32_t participant) noexcept;

        /// @param player Character integrated locally by the server.
        /// @param now Current simulation time in milliseconds.
        /// @param participant Session identity to distinguish reused slots.
        void UpdateLocal(const Player& player, std::uint64_t now, std::uint32_t participant) noexcept;

        /// @param player Latest valid peer pose.
        /// @param participant Current occupant of the slot.
        /// @param current Local streaming unit.
        /// @return Whether one side has advanced a gate from the last common unit.
        bool Crossing(const Player& player, std::uint32_t participant, unsigned current) const noexcept;

        /// @return Body and view at the current presentation time.
        const PlayerFrame& GetFrame() const noexcept
        {
            return frame;
        }

    private:
        /// One sample on the receiver's presentation timeline.
        struct Sample
        {
            PlayerFrame Pose;      ///< Body and camera evaluated on the same server tick.
            std::uint64_t Due = 0; ///< Local time to reach this pose.
        };

        /// @param player Current server state.
        /// @param participant Current identity in the slot.
        /// @return Whether the previous pose belongs to the same uninterrupted life.
        bool Continuous(const Player& player, std::uint32_t participant) const noexcept;

        /// @param player Current server state.
        /// @param participant Current identity in the slot.
        void Remember(const Player& player, std::uint32_t participant) noexcept;

        /// @param due Due time of the incoming pose at the original speed.
        /// @param limit Latest permitted time for the incoming pose.
        void Compress(std::uint64_t due, std::uint64_t limit) noexcept;

        /// @param player Newly arrived sample.
        /// @param arrival Local time in milliseconds.
        /// @param participant Current identity in the slot.
        void Push(const Player& player, std::uint64_t arrival, std::uint32_t participant) noexcept;

        std::array<Sample, 6> samples{}; ///< Bounded history for a 30 Hz sender.
        PlayerFrame frame;               ///< Pose evaluated for the current title tick.
        std::uint64_t sampled = 0;       ///< Previous local gait tick.
        std::uint64_t received = 0;      ///< Arrival time of the latest sample.
        std::uint64_t relax = 0;         ///< Earliest time to reclaim headroom after the last late sample.
        std::uint32_t identity = 0;      ///< Source session ID for the current life.
        std::uint16_t stamp = 0;         ///< Server time modulo 65536 ms.
        std::uint8_t level = 0;          ///< Current mission.
        std::uint8_t load = 0;           ///< Current load generation.
        std::uint8_t unit = 0;           ///< Current streaming unit.
        bool active = false;             ///< Live and under player control at the last sample.
        std::uint8_t first = 0;          ///< Oldest active sample.
        std::uint8_t count = 0;          ///< Number of queued poses.
    };
}
