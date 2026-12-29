#pragma once

#include <multiplayer/API.hpp>

namespace multiplayer::protocol
{
    /// One mono Opus frame. A one-byte zero closes a burst without encoding silence.
    struct Voice
    {
        static constexpr std::size_t Rate = 48000;        ///< PCM sample rate.
        static constexpr std::size_t Samples = Rate / 50; ///< Twenty milliseconds of speech.
        static constexpr std::size_t Limit = 96;          ///< Maximum compressed bytes, including the Opus header.

        std::uint32_t Serial = 0;                  ///< Per-sender playout counter, independent of gameplay sequencing.
        std::uint8_t Size = 1;                     ///< Encoded bytes, one for the end marker.
        std::array<std::uint8_t, Limit> Data = {}; ///< Payload copied out of the datagram.

        /// @return Wire payload, empty on an invalid length.
        Bytes Payload() const noexcept
        {
            return Size <= Limit ? Bytes(Data).first(Size) : Bytes{};
        }

        /// @param payload Borrowed UDP body.
        /// @return Whether the packet is exactly one bounded mono frame or the end marker.
        MULTIPLAYER_API static bool Valid(Bytes payload) noexcept;
    };
}
