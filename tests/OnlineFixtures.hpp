#pragma once

#include <multiplayer/protocol/compat/Title.hpp>

#include <algorithm>

/// Synthetic lobby and packet fixtures, with byte offsets independent of the codec.
namespace online
{
    using namespace multiplayer::protocol::compat;

    constexpr std::uint32_t Room = 123456789; ///< Test lobby number.
    constexpr std::uint32_t Owner = 41;       ///< Provider handle, never a packet field.
    constexpr std::array Fields{
        Attribute{ "build", "7BE592AB" }, Attribute{ "room", "123456789" },
        Attribute{ "title", "SQUAD 17" }, Attribute{ "mission", "2" },
        Attribute{ "skill", "1" }, Attribute{ "lives", "7" },
        Attribute{ "fire", "1" }, Attribute{ "silver", "1" },
        Attribute{ "localPlayers", "1" }, Attribute{ "ping", "65" },
        Attribute{ "seat2", "-" }, Attribute{ "seat3", "-" }, Attribute{ "seat4", "-" }
    };                                                                                 ///< Settings supplied by a synthetic online provider.
    constexpr Lobby Advert{ "BLCKONLINE1", "BLCK1H2WX3P", Owner, 4, 3, true, Fields }; ///< Host and one local guest.
    constexpr Identity Local{ 0x1D224488, 0x37A301 };                                  ///< Synthetic guest identifiers.

    using Packet = std::array<std::uint8_t, 2684>; ///< Logical title or game update.

    /// @param packet Synthetic message storage.
    /// @param offset First byte of a little-endian word.
    /// @param value Word to place.
    inline void Put(std::span<std::uint8_t> packet, std::size_t offset, std::uint32_t value)
    {
        for (unsigned byte = 0; byte < 4; ++byte)
            packet[offset + byte] = static_cast<std::uint8_t>(value >> (byte * 8));
    }

    /// @param flags Low byte with seats and title handshake bits.
    /// @param page One-based selection.
    /// @return Owner announcement with four seats, seven lives, silver, friendly fire and compact support.
    inline Packet Announce(std::uint8_t flags = 0x17, std::uint8_t page = 3)
    {
        Packet data{};
        Put(data, 0, 0x354E4C42);
        Put(data, 4, Room);
        Put(data, 524, 0x39870080u | (static_cast<std::uint32_t>(page) << 8) | flags);
        Put(data, 2348, 0x7BE592AB);
        return data;
    }
}
