#include <multiplayer/platform/Socket.hpp>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstring>

namespace multiplayer::platform
{
    namespace
    {
        /// @param peer IPv4 endpoint.
        /// @return Socket address for bind or sendto.
        sockaddr_in Address(Endpoint peer)
        {
            sockaddr_in value = {};
            value.sin_family = AF_INET;
            value.sin_port = htons(peer.Port);
            std::memcpy(&value.sin_addr, peer.Address.data(), 4);
            return value;
        }
    }

    Socket::~Socket()
    {
        Close();
    }

    bool Socket::Open(Endpoint& local, bool broadcast) noexcept
    {
        if (handle != Invalid)
            return false;
        const int descriptor = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
        if (descriptor < 0)
            return false;
        auto address = Address(local);
        socklen_t length = sizeof(address);
        const int enabled = 1;
        if ((broadcast && setsockopt(descriptor, SOL_SOCKET, SO_BROADCAST, &enabled, sizeof(enabled))) ||
            bind(descriptor, reinterpret_cast<const sockaddr*>(&address), length) || getsockname(descriptor, reinterpret_cast<sockaddr*>(&address), &length))
        {
            close(descriptor);
            return false;
        }
        local.Port = ntohs(address.sin_port);
        handle = descriptor;
        return true;
    }

    void Socket::Close() noexcept
    {
        if (handle != Invalid)
        {
            close(static_cast<int>(handle));
            handle = Invalid;
        }
    }

    bool Socket::Send(Endpoint peer, Bytes data) const noexcept
    {
        const auto address = Address(peer);
        return sendto(static_cast<int>(handle), data.data(), data.size(), 0, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == static_cast<ssize_t>(data.size());
    }

    int Socket::Receive(Endpoint& peer, std::span<std::uint8_t> data) const noexcept
    {
        sockaddr_in address = {};
        socklen_t length = sizeof(address);
        const auto count = recvfrom(static_cast<int>(handle), data.data(), data.size(), MSG_TRUNC, reinterpret_cast<sockaddr*>(&address), &length);
        if (count < 0)
            return -1;
        if (static_cast<std::size_t>(count) > data.size())
            return 0;
        peer.Port = ntohs(address.sin_port);
        std::memcpy(peer.Address.data(), &address.sin_addr, 4);
        return static_cast<int>(count);
    }
}
