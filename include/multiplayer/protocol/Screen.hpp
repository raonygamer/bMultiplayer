#pragma once

#include <multiplayer/platform/ScreenShare.hpp>
#include <multiplayer/protocol/Packet.hpp>
#include <multiplayer/protocol/Voice.hpp>

namespace multiplayer::protocol
{
    /// The publisher's offer and the receiver's one explicit subscription.
    /// Both identities change independently of seat, including a restart in the same room.
    struct MULTIPLAYER_API ScreenSignal
    {
        static constexpr std::uint8_t Audio = 1;   ///< Receive only if playback capture is offered.
        static constexpr std::uint8_t Video = 2;   ///< Receive the H.264 stream.
        static constexpr std::uint8_t Refresh = 4; ///< Awaiting an independent picture.
        static constexpr std::uint8_t Sound = 8;   ///< Publisher includes playback audio.
        static constexpr std::size_t Size = 16;    ///< Encoded bytes excluding routing.

        std::uint32_t Stream = 0;       ///< Publication generation scoped to this sender, zero while stopped.
        std::uint32_t Source = 0;       ///< Selected publisher's assigned participant ID.
        std::uint32_t Watching = 0;     ///< Selected generation, never follows an occupant change.
        platform::ShareQuality Quality; ///< Fixed for the lifetime of a grant.
        std::uint8_t Flags = 0;         ///< Independent publication and subscription options.

        /// @param output At least Size writable bytes.
        void Encode(Output output) const noexcept;
        /// @param body Entire control frame.
        /// @return Validated announcement or no value.
        static std::optional<ScreenSignal> Decode(Bytes body) noexcept;
        /// @param id Publisher identity.
        /// @param stream Current offer generation.
        /// @param track Audio or Video.
        /// @return Whether the named component is requested from this source.
        bool Accepts(std::uint32_t id, std::uint32_t stream, std::uint8_t track) const noexcept;
    };

    /// A single ordered fragment. Submit only complete pictures to a decoder.
    /// Media is split below the reliable channel's queue capacity to leave room for gameplay.
    class MULTIPLAYER_API ScreenPicture final : public foundry::network::PacketOf<ScreenPicture, CampaignVersion>
    {
    public:
        static constexpr std::string_view Name = "multiplayer:picture";    ///< Separate from the datagram envelope.
        static constexpr std::size_t Chunk = 48 * 1024;                    ///< Per reliable send.
        static constexpr std::size_t Limit = platform::ScreenShare::Limit; ///< Access unit upper bound.

        std::uint8_t Route = 0;      ///< Destination and sender seats.
        std::uint32_t Sender = 0;    ///< Authenticated source identity.
        std::uint32_t Recipient = 0; ///< Next hop's current occupant.
        std::uint32_t Stream = 0;    ///< Explicit publication generation.
        std::uint32_t Serial = 0;    ///< Picture counter shared by all fragments.
        std::uint32_t Total = 0;     ///< Bytes of the complete access unit.
        std::uint32_t Offset = 0;    ///< Always a multiple of Chunk.
        bool Key = false;            ///< Includes fresh parameter sets and an IDR.
        Bytes Data;                  ///< Borrowed on send and owned on receipt.

        /// @return Whether routing and sizes describe one canonical fragment.
        bool IsValid() const noexcept;
        /// @param reader Bounded reliable frame.
        /// @return Whether the complete fragment was read.
        bool ReadPayload(Reader& reader) override;
        /// @param writer Reliable output.
        /// @return Whether the complete fragment was written.
        bool WritePayload(Writer& writer) const override;

    private:
        std::array<std::uint8_t, Chunk> storage; ///< No allocation from a remote length.
    };
}
