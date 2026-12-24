#include <multiplayer/platform/Socket.hpp>

#include <winsock2.h>
#include <ws2tcpip.h>

#include <cstring>

namespace multiplayer::platform
{
    namespace
    {
        /// @param peer IPv4 endpoint.
        /// @return Winsock address for bind or sendto.
        sockaddr_in WinsockAddress(Endpoint peer)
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
        WSADATA services = {};
        if (handle != Invalid || WSAStartup(MAKEWORD(2, 2), &services))
            return false;
        handle = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (handle == INVALID_SOCKET)
        {
            WSACleanup();
            return false;
        }
        auto address = WinsockAddress(local);
        int length = sizeof(address);
        u_long enabled = 1;
        if ((broadcast && setsockopt(handle, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&enabled), sizeof(enabled))) ||
            ioctlsocket(handle, FIONBIO, &enabled) || bind(handle, reinterpret_cast<const sockaddr*>(&address), length) ||
            getsockname(handle, reinterpret_cast<sockaddr*>(&address), &length))
        {
            Close();
            return false;
        }
        local.Port = ntohs(address.sin_port);
        return true;
    }

    void Socket::Close() noexcept
    {
        if (handle != Invalid)
        {
            closesocket(handle);
            handle = Invalid;
            WSACleanup();
        }
    }

    bool Socket::Send(Endpoint peer, Bytes data) const noexcept
    {
        const auto address = WinsockAddress(peer);
        const int size = static_cast<int>(data.size());
        return sendto(handle, reinterpret_cast<const char*>(data.data()), size, 0, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) == size;
    }

    int Socket::Receive(Endpoint& peer, std::span<std::uint8_t> data) const noexcept
    {
        sockaddr_in address = {};
        int length = sizeof(address);
        const int count = recvfrom(handle, reinterpret_cast<char*>(data.data()), static_cast<int>(data.size()), 0, reinterpret_cast<sockaddr*>(&address), &length);
        if (count == SOCKET_ERROR)
            return WSAGetLastError() == WSAEMSGSIZE ? 0 : -1;
        peer.Port = ntohs(address.sin_port);
        std::memcpy(peer.Address.data(), &address.sin_addr, 4);
        return count;
    }
}
