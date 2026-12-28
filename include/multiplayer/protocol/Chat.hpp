#pragma once

#include <multiplayer/API.hpp>

#include <optional>
#include <string_view>

namespace multiplayer::protocol
{
    /// An occupant at one instant. A vacant or recycled seat never matches.
    struct Addressee
    {
        std::uint8_t Slot = Unassigned; ///< Unassigned means the whole squad.
        std::uint32_t Participant = 0;  ///< Session identity, zero only for a broadcast.

        /// @return Whether this identifies a single player.
        bool Direct() const noexcept
        {
            return Slot != Unassigned;
        }

        /// @return Whether the seat and identity form a legal address.
        bool Valid() const noexcept
        {
            return Direct() ? Slot < Capacity && Participant : !Participant;
        }
    };

    /// Borrowed chat record. A submission carries only the destination and text.
    /// The server supplies the author on the authenticated return path.
    struct Chat
    {
        static constexpr std::size_t Limit = 192;     ///< UTF-8 bytes per line.
        static constexpr std::size_t Length = 120;    ///< Maximum printable characters.
        static constexpr std::size_t AddressSize = 5; ///< One slot and a little-endian participant ID.

        Addressee Author;      ///< Only populated by the server.
        Addressee Target;      ///< Squad or a specific occupant.
        std::string_view Text; ///< Message only. Never interpreted as a remote command.

        /// @param code Unicode scalar from the composer or a packet.
        /// @return Whether the game's Western alphabet can display it as visible text.
        static constexpr bool Printable(char32_t code) noexcept
        {
            return (code >= U' ' && code <= U'~') || (code >= 0xA1 && code <= 0xFF && code != 0xAD);
        }

        /// @param text Complete line.
        /// @return Whether the line is bounded, printable, nonempty and canonically encoded.
        MULTIPLAYER_API static bool Valid(std::string_view text) noexcept;

        /// @param data Bounded TCP payload.
        /// @param relay True only for a server delivery.
        /// @return A view of a well-formed message, or none.
        MULTIPLAYER_API static std::optional<Chat> Decode(Bytes data, bool relay) noexcept;

        /// @param output Available wire storage.
        /// @return Bytes used, zero if invalid. An absent author produces a submission.
        MULTIPLAYER_API std::size_t Encode(std::span<std::uint8_t> output) const noexcept;
    };
}
