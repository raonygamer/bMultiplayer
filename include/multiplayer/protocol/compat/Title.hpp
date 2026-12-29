#pragma once

#include <multiplayer/protocol/compat/Envelope.hpp>
#include <multiplayer/protocol/compat/Listing.hpp>

/// Versioned online room and title message formats.
namespace multiplayer::protocol::compat
{
    /// Reconnect identifiers supplied by the caller, distinct from authenticated provider identity.
    struct Identity
    {
        std::uint32_t Member = 0;  ///< Nonzero local installation key scoped to this room.
        std::uint32_t Session = 0; ///< Nonzero 22-bit incarnation, retained across transport reconnects only.

        /// @return Whether both identifiers fit in a title hello and a player update.
        bool Valid() const noexcept
        {
            return Member && Session && Session <= 0x3FFFFF;
        }
    };

    /// Host's selection and the negotiated capabilities of a v3.0.2 title exchange.
    struct Title
    {
        static constexpr std::uint32_t Tag = 0x354E4C42;         ///< BLN5.
        static constexpr std::uint32_t Fingerprint = 0x7BE592AB; ///< Numeric representation of Listing::Build.
        static constexpr std::size_t MembersOffset = 524;        ///< Follows four 128-byte player records.
        static constexpr std::size_t StampsOffset = 2348;        ///< Follows the encounter table.

        Settings Rules;           ///< Confirmed room settings.
        std::uint8_t Members = 1; ///< Occupied seats, bit zero for the owner.
        std::uint8_t Page = 0;    ///< Campaign order, numbered from one.
        bool Ready = false;       ///< Owner has opened the title lobby.
        bool Start = false;       ///< Owner has requested acknowledgements for this page.
        bool Compact = false;     ///< Owner accepts compressed unfragmented messages.

        /// @param packet Reassembled owner datagram.
        /// @param room Selected directory row.
        /// @return A compatible title message, or no message for a different build, room, direction or invalid field.
        MULTIPLAYER_API static std::optional<Title> Read(Bytes packet, const Listing& room) noexcept;

        /// @param output Scratch storage for one logical message.
        /// @param room Numeric packet room.
        /// @param identity Reconnect identifiers for this room.
        /// @param ready Whether the local lobby is open and the owner is ready.
        /// @param launch Whether to acknowledge the locked selection.
        /// @return Unframed guest message in @p output, empty for invalid arguments.
        MULTIPLAYER_API Bytes Write(std::span<std::uint8_t, Envelope::MaxPacket> output, std::uint32_t room, Identity identity, bool ready, bool launch) const noexcept;
    };
}
