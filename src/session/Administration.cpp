#include <multiplayer/session/Session.hpp>

namespace multiplayer::session
{
    using namespace protocol;

    bool Session::IsOperator(std::uint8_t slot) const noexcept
    {
        return room.IsDedicatedServer() && slot && slot < Capacity && peers[slot].ID && peers[slot].Operator;
    }

    bool Session::SetOperator(std::uint8_t slot, bool grant) noexcept
    {
        if (!room.IsDedicatedServer() || !slot || slot >= Capacity || !peers[slot].ID)
            return false;
        auto& peer = peers[slot];
        if (peer.Operator != grant)
        {
            peer.Operator = grant;
            peer.Request.reset();
            if (!++peer.Revision)
                ++peer.Revision;
            peer.Notify = true;
        }
        return true;
    }

    void Session::InvalidateOrders() noexcept
    {
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            auto& peer = peers[slot];
            if (!peer.ID)
                continue;
            if (!++peer.Revision)
                ++peer.Revision;
            peer.Request.reset();
            peer.Notify = true;
        }
    }

    void Session::SetAdministration(Administration status, std::uint8_t load) noexcept
    {
        if (!room.IsDedicatedServer())
            return;
        status.Operator = false;
        status.Revision = 0;
        if (room.Control == status && adminLoad == load)
            return;
        adminLoad = load;
        room.Control = status;
        InvalidateOrders();
    }

    void Session::SendAdministration(std::uint8_t slot)
    {
        auto& peer = peers[slot];
        const auto& status = room.Control;
        Write(outgoing, 0, peer.Revision);
        outgoing[4] = status.Level;
        outgoing[5] = status.Difficulty;
        outgoing[6] = peer.Operator | (status.Playing << 1) | (status.Waiting << 2);
        outgoing[7] = 0;
        if (Transmit(slot, Kind::Authority, 8))
            peer.Notify = false;
    }

    bool Session::Request(const Order& request)
    {
        if (!room.Dedicated || room.Mode != Role::Guest || !room.Control.Operator || room.Local >= Capacity)
            return false;
        Write(outgoing, 0, room.Control.Revision);
        outgoing[4] = static_cast<std::uint8_t>(request.Action);
        outgoing[5] = request.Level;
        outgoing[6] = request.Difficulty;
        outgoing[7] = 0;
        return Validate(Kind::Order, Bytes(outgoing).first(8)) && Transmit(0, Kind::Order, 8);
    }

    void Session::Manage(const Header& header, Bytes body) noexcept
    {
        const auto revision = Read<std::uint32_t>(body, 0);
        if (header.Type == Kind::Authority)
        {
            auto& status = room.Control;
            if (!room.Dedicated || room.Mode != Role::Guest || (status.Revision && !IsNewer(revision, status.Revision)))
                return;
            status = { revision, body[4], body[5], bool(body[6] & 1), bool(body[6] & 2), bool(body[6] & 4) };
            return;
        }
        const std::uint8_t slot = header.Route & 15;
        if (!IsOperator(slot))
            return;
        auto& peer = peers[slot];
        if (revision != peer.Revision || peer.Request || (peer.LastOrder && !IsNewer(header.Sequence, peer.LastOrder)))
            return;
        peer.LastOrder = header.Sequence;
        peer.Request = Order{ static_cast<Decision>(body[4]), body[5], body[6] };
    }

    std::optional<Order> Session::TakeOrder() noexcept
    {
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            const auto& peer = peers[slot];
            if (peer.Request && IsOperator(slot))
            {
                const auto result = peer.Request;
                InvalidateOrders();
                return result;
            }
        }
        return {};
    }
}
