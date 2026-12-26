#pragma once

#include <multiplayer/Export.hpp>

#include <array>
#include <cstddef>
#include <span>

namespace multiplayer::campaign
{
    /// Packed translations and XYZW rotations in a format-four animation track.
    /// @note USA 0x959A0 dispatches each channel. 0x957F0 expands a quaternion
    ///       component by inserting a zero byte below the stored 24 bits.
    class MULTIPLAYER_API JointTrack
    {
    public:
        using Key = std::array<float, 4>; ///< One translation or rotation sample.

        /// @param data Start of the next channel, advanced on success.
        /// @param keys Destination for one joint's keys.
        /// @param rotation True for a quaternion channel.
        /// @return False for truncated, inconsistent or unsupported data.
        static bool Read(std::span<const std::byte>& data, std::span<Key> keys, bool rotation) noexcept;
    };
}
