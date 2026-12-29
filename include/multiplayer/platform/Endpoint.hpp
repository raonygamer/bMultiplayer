#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <string>

/// Campaign address parsing.
namespace multiplayer::platform
{
    /// IPv4 bytes in wire order and port in host order.
    struct MULTIPLAYER_API Endpoint
    {
        std::array<std::uint8_t, 4> Address = {}; ///< Numeric IPv4 address.
        std::uint16_t Port = 0;                   ///< TCP and UDP port.
        /// @param text Four decimal octets separated by dots.
        /// @return Whether an IPv4 address was read, leaving the port untouched.
        bool Parse(std::string_view text) noexcept;

        /// @return True for a unicast destination supported by the campaign protocol.
        bool IsUnicast() const noexcept
        {
            return Address[0] && Address[0] < 224;
        }

        /// @return Dotted decimal address without leading zeroes.
        std::string Text() const;

        /// @param other Peer to compare.
        /// @return Whether both endpoints identify the same peer.
        bool operator==(const Endpoint& other) const noexcept = default;
    };
}
