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
            !keep(listener.Register<Enter>(owner, [this](const Enter& request, const net::Connection& peer, net::Transport via)
        {
            if (!peer.IsLocal() && via == net::Transport::TCP)
                Admit(request, peer);
        })) ||
            !keep(listener.Register<Removal>(owner, [this](const Removal& message, const net::Connection& peer, net::Transport via)
        {
            if (room.Mode == Role::Guest && !peer.IsLocal() && via == net::Transport::TCP)
            {
                room.Error = message.Reason;
                registration.Close();
            }
        })) ||
            !keep(listener.Register<Assignment>(owner, [this](const Assignment& assignment, const net::Connection& peer, net::Transport via)
        {
            if (!peer.IsLocal() && via == net::Transport::TCP)
                Assign(assignment, peer);
        })))
            return false;
        if (!keep(listener.Register<ScreenPicture>(owner, [this](const ScreenPicture& picture, const net::Connection& peer, net::Transport via)
        {
            if (peer.IsLocal() || via != net::Transport::TCP)
                return;
            const auto source = picture.Route & 15;
            if (picture.Route >> 4 != room.Local || picture.Sender != peers[source].ID || picture.Recipient != incarnation ||
                (room.Dedicated && !source))
                return;
            const auto& link = peers[room.Mode == Role::Host ? source : 0].Link;
            if (link && peer.GetID() == link->GetID())
                sharing.Receive(picture);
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

    Audience Session::GetSpeakers() const noexcept
    {
        Audience result{};
        if (room.GetLocalPlayer() < Capacity)
        {
            for (auto slot = room.FirstPlayer(); slot < Capacity; ++slot)
                if (slot != room.Local && peers[slot].ID != chat.muted[slot] && (room.Members & (1u << slot)))
                    result[slot] = peers[slot].ID;
        }
        return result;
    }

    bool Session::Speak(const Voice& frame)
    {
        const auto payload = frame.Payload();
        if (room.Local >= Capacity || room.IsDedicatedServer() || !incarnation || !Voice::Valid(payload))
            return false;
        if (room.Mode == Role::Host)
            return ForwardVoice(0, frame.Serial, payload);
        const auto& hostPeer = peers[0];
        return room.Mode == Role::Guest && hostPeer.Link &&
               SendFrame(*hostPeer.Link, { Kind::Radio, room.Local, incarnation, hostPeer.ID, frame.Serial }, payload);
    }

    std::optional<Voice> Session::Listen(std::uint8_t slot) noexcept
    {
        if (slot >= Capacity || slot == room.Local || !peers[slot].ID || chat.muted[slot] == peers[slot].ID)
            return {};
        return peers[slot].Voice.Take();
    }

    bool Session::ForwardVoice(std::uint8_t source, std::uint32_t serial, Bytes body)
    {
        bool sent = false;
        for (std::uint8_t target = 1; target < Capacity; ++target)
        {
            const auto& recipient = peers[target];
            if (source == target || !recipient.Link || !recipient.ID)
                continue;
            const auto route = static_cast<std::uint8_t>((target << 4) | source);
            sent |= SendFrame(*recipient.Link, { Kind::Radio, route, peers[source].ID, recipient.ID, serial }, body);
        }
        return sent;
    }

    void Session::ReplicatePeers()
    {
        for (std::uint8_t source = 1; source < Capacity; ++source)
        {
            auto& peer = peers[source];
            if (!peer.PoseChanged && !peer.ArmsChanged)
                continue;
            const bool pose = std::exchange(peer.PoseChanged, false);
            const bool arms = std::exchange(peer.ArmsChanged, false);
            if (!GetPlayer(source))
                continue;
            if (pose)
            {
                peer.Pose.SampleTime = static_cast<std::uint16_t>(now);
                EncodeState(outgoing, peer.Pose, {});
            }
            for (std::uint8_t target = 1; target < Capacity; ++target)
            {
                const auto& recipient = peers[target];
                if (source == target || !recipient.Link)
                    continue;
                const auto route = static_cast<std::uint8_t>((target << 4) | source);
                if (pose)
                    SendFrame(*recipient.Link, { Kind::State, route, peer.ID, recipient.ID, ++sequence }, Bytes(outgoing).first(StateSize));
                if (arms)
                    SendFrame(*recipient.Link, { Kind::Arms, route, peer.ID, recipient.ID, ++sequence }, traffic[source].IncomingArms);
            }
        }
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
        if (type == Kind::Share || type == Kind::Playback)
        {
            if (target == room.Local && header.Session && header.Recipient && !(room.Dedicated && !source))
                sharing.Receive(header, body);
            return;
        }
        if (type == Kind::Radio)
        {
            // The connection and both incarnations above must match before voice enters
            // its own budget. Voice never spends the gameplay allowance or keeps a seat alive.
            if (target != room.Local || !header.Session || !header.Recipient || (room.Dedicated && !source))
                return;
            if (peers[source].Voice.Accept(header.Sequence, body, now, !room.IsDedicatedServer() && chat.muted[source] != header.Session) && room.Mode == Role::Host)
                ForwardVoice(source, header.Sequence, body);
            return;
        }
        if (room.Mode == Role::Host)
        {
            if (type != Kind::Controls && type != Kind::Name && type != Kind::Arms && type != Kind::Press &&
                type != Kind::Item && type != Kind::Say && !(type == Kind::Order && room.IsDedicatedServer()))
                return;
            auto& sender = peers[source];
            if (now - sender.Window >= 1000)
            {
                sender.Window = now;
                sender.Frames = 0;
            }
            // Guest traffic terminates on route zero. Allow several times the regular
            // state and animation cadence for ordered bursts and network jitter.
            if (target || sender.Frames >= 256)
                return;
            ++sender.Frames;
        }
        else if (target != room.Local || type == Kind::Controls || type == Kind::Press || type == Kind::Item || type == Kind::Say || type == Kind::Name || type == Kind::Order || (source && type != Kind::State && type != Kind::Arms))
            return;
        Apply(header, body);
    }
}
