#include <multiplayer/session/Session.hpp>

#include <utility>

namespace multiplayer::session
{
    using namespace protocol;

    namespace
    {
        /// @tparam Type Packet identifier and corresponding transport.
        /// @param destination Admitted connection.
        /// @param header Logical route.
        /// @param payload Borrowed until Send returns.
        /// @return Whether the runtime accepted this frame.
        template <Kind Type>
        bool Deliver(const net::Connection& destination, const Header& header, Bytes payload)
        {
            Frame<Type> packet;
            packet.Routing = header;
            packet.Payload = payload;
            return destination.Send(packet, PathFor(Type)).has_value();
        }

        /// @param destination Next physical hop.
        /// @param header Validated frame metadata.
        /// @param payload Bounded frame body.
        /// @return Whether the next hop accepted the packet.
        bool SendFrame(const net::Connection& destination, const Header& header, Bytes payload)
        {
            static constexpr auto Senders = []<std::size_t... Indices>(std::index_sequence<Indices...>)
            {
                return std::array{ &Deliver<static_cast<Kind>(Indices)>... };
            }(std::make_index_sequence<static_cast<unsigned>(Kind::Count)>());
            return Senders[static_cast<unsigned>(header.Type)](destination, header, payload);
        }
    }

    bool Session::Subscribe()
    {
        const auto context = registration.GetContext();
        const auto listener = context.GetPacketListener();
        const auto keep = [&](net::PacketListener::Binding binding)
        {
            if (!binding)
                return false;
            subscriptions.push_back(std::move(*binding));
            return true;
        };
        if (!keep(context.GetConnectionListener().Subscribe(owner, [this](const net::ConnectionEvent& event)
        {
            ConnectionChanged(event);
        })) ||
            !keep(listener.Register<Compatibility>(owner, [this](const Compatibility& other, const net::Connection& peer, net::Transport via)
        {
            if (!peer.IsLocal() && via == net::Transport::TCP)
                Check(other, peer);
        })) ||
            !keep(listener.Register<Assignment>(owner, [this](const Assignment& assignment, const net::Connection& peer, net::Transport via)
        {
            if (!peer.IsLocal() && via == net::Transport::TCP)
                Assign(assignment, peer);
        })))
            return false;
        const auto bind = [&]<Kind Type>()
        {
            return keep(listener.Register<Frame<Type>>(owner, [this](const Frame<Type>& packet, const net::Connection& peer, net::Transport via)
            {
                if (!peer.IsLocal() && via == PathFor(Type))
                    Dispatch(peer, packet.Routing, packet.Payload);
            }));
        };
        return [&]<std::size_t... Indices>(std::index_sequence<Indices...>)
        {
            return (bind.template operator()<static_cast<Kind>(Indices)>() && ...);
        }(std::make_index_sequence<static_cast<unsigned>(Kind::Count)>());
    }

    bool Session::Transmit(std::uint8_t index, Kind type, std::size_t size)
    {
        const auto& link = peers[room.Mode == Role::Host ? index : 0].Link;
        if (!link || size > DatagramSize - HeaderSize)
            return false;
        const auto route = static_cast<std::uint8_t>((index << 4) | room.Local);
        return SendFrame(*link, { type, route, incarnation, peers[index].ID, ++sequence }, Bytes(outgoing).first(size));
    }

    void Session::Dispatch(const net::Connection& from, const Header& header, Bytes body)
    {
        const auto type = header.Type;
        const std::uint8_t source = header.Route & 15;
        const std::uint8_t target = header.Route >> 4;
        if (room.Local >= Capacity || source >= Capacity || target >= Capacity || source == target || source == room.Local ||
            header.Session != peers[source].ID || header.Recipient != peers[target].ID)
            return;
        const auto& link = peers[room.Mode == Role::Host ? source : 0].Link;
        if (!link || from.GetID() != link->GetID())
            return;
        if (source && type != Kind::State && type != Kind::Arms && type != Kind::Shots && !(type == Kind::World && !target))
            return;
        if (room.Mode == Role::Host)
        {
            auto& sender = peers[source];
            if (now - sender.Window >= 1000)
            {
                sender.Window = now;
                sender.Frames = 0;
            }
            // Eight destinations at 30 Hz, allowing pose, arms and event batches plus jitter.
            if (sender.Frames >= 1024)
                return;
            ++sender.Frames;
            if (target)
            {
                if (!peers[target].Link)
                    return;
                if (type == Kind::State)
                {
                    Player player;
                    Receipts receipts;
                    if (!DecodeState(body, player, receipts))
                        return;
                }
                SendFrame(*peers[target].Link, header, body);
                return;
            }
        }
        else if (target != room.Local)
            return;
        Apply(header, body);
    }
}
