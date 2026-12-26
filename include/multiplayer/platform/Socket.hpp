#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <string>

/// Platform-owned datagram transport.
namespace multiplayer::platform
{
    /// IPv4 bytes in wire order and port in host order.
    struct MULTIPLAYER_API Endpoint
    {
        std::array<std::uint8_t, 4> Address = {}; ///< Numeric IPv4 address.
        std::uint16_t Port = 0;                   ///< UDP port.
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

    /// One nonblocking IPv4 UDP socket.
    class MULTIPLAYER_API Socket
    {
    public:
        /// Starts closed.
        Socket() = default;
        /// Releases the socket and platform services.
        ~Socket();
        /// Keeps a single owner.
        Socket(const Socket&) = delete;
        /// Keeps a single owner.
        Socket& operator=(const Socket&) = delete;

        /// @param local Address to bind, updated with the assigned port.
        /// @param broadcast Enable sending discovery broadcasts.
        /// @return Whether the endpoint is ready.
        bool Open(Endpoint& local, bool broadcast) noexcept;
        /// Releases an open endpoint.
        void Close() noexcept;
        /// @param peer Target endpoint.
        /// @param data One datagram.
        /// @return Whether the entire packet was accepted.
        bool Send(Endpoint peer, Bytes data) const noexcept;
        /// @param peer Source endpoint on success.
        /// @param data Space for the datagram.
        /// @return Bytes received, zero for discarded packets, negative when the queue is empty.
        int Receive(Endpoint& peer, std::span<std::uint8_t> data) const noexcept;

    private:
        static constexpr std::uintptr_t Invalid = ~std::uintptr_t(0); ///< No transport.
        std::uintptr_t handle = Invalid;                              ///< Native handle.
    };
}
