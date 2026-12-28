#pragma once

#include <multiplayer/Export.hpp>

#include <array>
#include <cstdint>
#include <span>

/// Guest protocol for v3.0.2 online rooms. Native sessions never dispatch these frames.
namespace multiplayer::protocol::compat
{
    using Bytes = std::span<const std::uint8_t>; ///< Non-owning wire data.

    /// Sizes of the online transport and its word-presence encoding.
    struct Envelope
    {
        static constexpr std::size_t MaxPacket = 2684;                           ///< Four poses, combat table and reserved tail.
        static constexpr std::size_t MaxDatagram = 1170;                         ///< Application payload of one online P2P message.
        static constexpr std::size_t Header = 16;                                ///< Fragment framing, little endian.
        static constexpr std::size_t Chunk = MaxDatagram - Header;               ///< Fragment stride including unaligned word splits.
        static constexpr std::size_t Packed = MaxPacket + (MaxPacket + 31) / 32; ///< Dense words plus bitmap.
        static constexpr std::size_t Parts = (Packed + Chunk - 1) / Chunk;       ///< Largest possible fragment count.
    };

    /// Reusable scratch storage. The caller sends one complete batch before encoding the next.
    class MULTIPLAYER_API Encoder
    {
    public:
        /// @param packet One logical, unframed message.
        /// @param serial Per-route fragment identifier, including wrap through zero.
        /// @param compact Whether the peer accepts packed single-datagram messages.
        /// @return Views into this encoder or @p packet, valid until either changes. Empty on invalid size.
        std::span<const Bytes> Encode(Bytes packet, std::uint32_t serial, bool compact) noexcept;

    private:
        std::array<std::array<std::uint8_t, Envelope::MaxDatagram>, Envelope::Parts> storage; ///< Transmit batches.
        std::array<Bytes, Envelope::Parts> parts;                                             ///< Occupied slices of the current batch.
    };

    /// Bounded reassembly for one authenticated owner and one connection generation.
    class MULTIPLAYER_API Decoder
    {
    public:
        /// @param datagram One complete message on the gameplay channel.
        /// @param now Monotonic receive time in milliseconds.
        /// @return An intact packet or an empty view for incomplete, duplicate or invalid input.
        /// The result borrows this decoder or the incoming datagram until the next receive.
        Bytes Receive(Bytes datagram, std::uint64_t now) noexcept;

        /// Retire outstanding parts and serials on leave, reconnect or owner change.
        void Reset() noexcept;

    private:
        /// One in-flight or recently completed fragment batch.
        struct Assembly
        {
            std::array<std::uint8_t, Envelope::Packed> Data; ///< Only received ranges may be read.
            std::uint64_t Started = 0;                       ///< First fragment receipt.
            std::uint32_t Serial = 0;                        ///< Unique within this connection's reorder window.
            std::uint16_t Size = 0;                          ///< Packed length, zero for a free slot.
            std::uint16_t Original = 0;                      ///< Length after expanding omitted words.
            std::uint8_t Mask = 0;                           ///< Received fragment bits.
        };

        /// @param stream Fully assembled presence mask followed by nonzero little-endian words.
        /// @param size Length of the expanded packet.
        /// @return A complete packet or an empty view if any bit or word is inconsistent.
        Bytes Expand(Bytes stream, std::size_t size) noexcept;

        std::array<Assembly, 16> pending;                      ///< Reorder space per owner, independent of sequence gaps.
        std::array<std::uint8_t, Envelope::MaxPacket> decoded; ///< Scratch for a completed packet.
    };
}
