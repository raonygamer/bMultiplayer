#include <multiplayer/session/Session.hpp>

#include <algorithm>

namespace multiplayer::session
{
    using namespace protocol;
    using platform::Endpoint;

    namespace
    {
        constexpr std::uint64_t SampleRate = 30; ///< Shared player and NPC updates per second.
        constexpr std::uint64_t Period = 1000;   ///< Milliseconds times SampleRate per update.
        constexpr std::uint64_t Tolerance = 2;   ///< Milliseconds allowed for whole-millisecond timestamps and frame jitter.
    }

    void Session::Dispatch(Endpoint from, Bytes packet)
    {
        const auto decoded = Decode(packet);
        if (!decoded)
            return;
        const auto& header = *decoded;
        const auto type = header.Type;
        const auto body = packet.subspan(HeaderSize);
        if (room.Mode == Role::Discover)
        {
            if (type == Kind::Offer)
                RecordOffer(from, header.Session, body);
            return;
        }
        const std::uint8_t source = header.Route & 15;
        const std::uint8_t target = header.Route >> 4;
        if (room.Mode == Role::Host)
        {
            if (type == Kind::Discover || type == Kind::Hello)
            {
                if (target || (source != Unassigned && (!source || source >= Capacity)))
                    return;
                // An offer already carries the retail identity. Report the other
                // release to browsers and direct guests without admitting them.
                if (type == Kind::Discover || std::memcmp(body.data(), identity.data(), 40))
                {
                    auto offer = Output(outgoing).subspan(HeaderSize);
                    std::memcpy(offer.data(), identity.data(), 40);
                    std::memcpy(offer.data() + 40, nickname.data(), 64);
                    offer[104] = room.Members == 255;
                    Transmit(Unassigned, Kind::Offer, 105, from);
                    return;
                }
                std::uint8_t slot = Unassigned;
                for (std::uint8_t i = 1; i < Capacity; ++i)
                {
                    if (peers[i].ID && peers[i].Address == from)
                    {
                        slot = i;
                        break;
                    }
                    if (!peers[i].ID && slot == Unassigned)
                        slot = i;
                }
                if (slot == Unassigned)
                {
                    Transmit(Unassigned, Kind::Full, 0, from);
                    return;
                }
                if (source != Unassigned && source != slot)
                    return;
                if (peers[slot].ID != header.Session)
                {
                    Clear(slot);
                    peers[slot].ID = header.Session;
                    peers[slot].Address = from;
                    room.Members |= 1 << slot;
                    nextControl = 0;
                }
                peers[slot].Heard = now;
                Transmit(slot, Kind::Welcome, 0);
                return;
            }
            if (!source || source >= Capacity || from != peers[source].Address || header.Session != peers[source].ID ||
                (type != Kind::State && type != Kind::Bye && type != Kind::Shots && type != Kind::World && type != Kind::Arms))
                return;
            if (target)
            {
                if (target >= Capacity || target == source || !peers[target].ID || type == Kind::Bye)
                    return;
                if (type == Kind::State)
                {
                    Player player;
                    Receipts receipts;
                    if (!DecodeState(body, player, receipts))
                        return;
                }
                socket.Send(peers[target].Address, packet);
                return;
            }
        }
        else
        {
            if (from != server || source >= Capacity)
                return;
            if (room.Local == Unassigned)
            {
                if (source)
                    return;
                if (target == Unassigned)
                {
                    if (type == Kind::Full)
                        room.Error = JoinError::Full;
                    else if (type == Kind::Offer && body[104] <= 1 && std::memcmp(body.data(), identity.data(), 40))
                        room.Error = JoinError::Revision;
                    else
                        return;
                    peers[0].Heard = now;
                    return;
                }
                if (type != Kind::Welcome || !target || target >= Capacity)
                    return;
                room.Local = target;
                room.Members = 1 | (1 << target);
                room.Error = JoinError::None;
                peers[0].ID = header.Session;
                peers[0].Heard = now;
                peers[target].ID = incarnation;
                nextSend = 0;
                return;
            }
            if (target != room.Local || source == room.Local || header.Session != peers[source].ID)
                return;
            if (source && type != Kind::State && type != Kind::Shots && type != Kind::World && type != Kind::Arms)
                return;
        }

        auto& peer = peers[source];
        auto& replication = traffic[source];
        switch (type)
        {
        case Kind::Bye:
            if (source)
            {
                Clear(source);
                nextControl = 0;
            }
            else
                Reset();
            return;
        case Kind::Roster:
        case Kind::Value:
            Control(header, body);
            break;
        case Kind::Arms:
            if (replication.SeenArms && !IsNewer(header.Sequence, replication.ArmSerial))
                return;
            replication.ArmSerial = header.Sequence;
            replication.SeenArms = replication.HaveArms = true;
            std::copy(body.begin(), body.end(), replication.IncomingArms.begin());
            break;
        case Kind::State: {
            Player sample;
            Receipts receipts;
            if ((peer.Sample && !IsNewer(header.Sequence, peer.Serial)) || !DecodeState(body, sample, receipts))
                return;
            const bool changed = peer.Pose.Load != sample.Load || !sample.Ready;
            if (changed)
                replication.Mission.Reset();
            if (changed || peer.Pose.Level != sample.Level || peer.Pose.Unit != sample.Unit)
                replication.ActorBytes = 0;
            auto& path = peer.Steps;
            if (!sample.Ready || sample.Joining || sample.Down || peer.Pose.Load != sample.Load || peer.Pose.Level != sample.Level ||
                peer.Pose.Unit != sample.Unit || now - peer.Sampled > Stale)
                path.First = path.End;
            if (sample.Ready && !sample.Joining && !sample.Down)
            {
                path.Points[path.End++ % path.Points.size()] = sample.Feet;
                if (path.End - path.First > path.Points.size())
                    ++path.First;
            }
            peer.Sample = true;
            peer.Serial = header.Sequence;
            peer.Sampled = now;
            peer.Pose = sample;
            replication.Acknowledge(receipts);
            break;
        }
        case Kind::Shots:
        case Kind::World:
            replication.Accept(type, body, now);
            break;
        case Kind::Mission:
        case Kind::NPC: {
            const auto& local = peers[room.Local].Pose;
            if (!local.Ready || !peer.Pose.Ready || local.Level != peer.Pose.Level)
                return;
            if (type == Kind::Mission)
            {
                if (body[12] == peer.Pose.Load && body[13] == local.Load)
                    replication.Mission.Append(body, header.Sequence);
            }
            else if (Read<Population>(body, 0).Matches(peer.Pose, local) && (!replication.ActorSerial || IsNewer(header.Sequence, replication.ActorSerial)))
            {
                replication.ActorSerial = header.Sequence;
                replication.ActorBytes = body.size() - sizeof(Population);
                std::copy(body.begin() + sizeof(Population), body.end(), replication.Actors.begin());
            }
            break;
        }
        default:
            return;
        }
        peer.Heard = now;
    }

    void Session::Flush(std::uint8_t slot, bool refresh)
    {
        auto body = Output(outgoing).subspan(HeaderSize);
        auto& replication = traffic[slot];
        const auto& local = peers[room.Local].Pose;
        if (refresh && room.Mode == Role::Host)
        {
            for (unsigned i = 0; i < Capacity; ++i)
                Write(body, i * 4, peers[i].ID);
            body[32] = room.Members;
            Transmit(slot, Kind::Roster, 33);
            for (const auto& value : values)
            {
                if (!value.ID)
                    continue;
                Write(body, 0, value.ID);
                Write(body, 4, peers[slot].ID);
                std::copy_n(value.Data.begin(), value.Size, body.begin() + 8);
                Transmit(slot, Kind::Value, 8 + value.Size);
            }
        }
        EncodeState(body, local, replication.GetReceipts());
        Transmit(slot, Kind::State, StateSize);
        if (replication.SendArms)
        {
            replication.SendArms = false;
            std::copy(replication.OutgoingArms.begin(), replication.OutgoingArms.end(), body.begin());
            Transmit(slot, Kind::Arms, ArmsSize);
        }
        for (unsigned i = 0; i < 2; ++i)
        {
            const auto size = replication.Outgoing[i].Pack(body, now);
            if (!size)
                continue;
            Write(body, 0, replication.Incoming[i].GetSequence());
            body[5] = i ? local.Load : 0;
            body[6] = i ? local.LoadLevel : 0;
            body[7] = 0;
            Transmit(slot, i ? Kind::World : Kind::Shots, size);
        }
        if (room.Mode != Role::Host)
            return;
        if (const auto size = replication.Mission.Pack(body, replication.Remote, local.Load, peers[slot].Pose.Load))
            Transmit(slot, Kind::Mission, size);
        if (replication.ActorBytes)
        {
            Population population;
            population.Unit = local.Unit;
            population.Host = local.Load;
            population.Guest = peers[slot].Pose.Load;
            population.Count = static_cast<std::uint8_t>(replication.ActorBytes / NPCSize);
            population.Level = local.Level;
            Write(body, 0, population);
            std::copy_n(replication.Actors.begin(), replication.ActorBytes, body.begin() + sizeof(Population));
            Transmit(slot, Kind::NPC, replication.ActorBytes + sizeof(Population));
            replication.ActorBytes = 0;
        }
    }

    bool Session::IsSampleDue(std::uint64_t time) const noexcept
    {
        return (time + Tolerance) * SampleRate >= nextSend;
    }

    void Session::BeginFrame(std::uint64_t time, const Player& sample)
    {
        if (room.Mode == Role::Offline)
            return;
        now = time;
        if (room.Local < Capacity)
        {
            auto& local = peers[room.Local];
            const bool changed = sample.Load != local.Pose.Load || (local.Pose.Ready && !sample.Ready);
            if (changed || sample.Level != local.Pose.Level || sample.Unit != local.Pose.Unit)
            {
                for (auto& peer : traffic)
                {
                    if (changed)
                        peer.Mission.Reset();
                    peer.ActorBytes = 0;
                }
            }
            local.Sample = true;
            local.Sampled = time;
            local.Pose = sample;
            local.Pose.Name = nickname;
        }

        if (room.Mode == Role::Discover)
        {
            for (auto i = offerCount; i > 0; --i)
                if (now - sources[i - 1].Seen > 2000)
                {
                    --offerCount;
                    sources[i - 1] = sources[offerCount];
                    offers[i - 1] = offers[offerCount];
                }
        }
        Buffer input;
        for (unsigned i = 0; i < 128; ++i)
        {
            Endpoint from;
            const int length = socket.Receive(from, input);
            if (length < 0)
                break;
            if (length)
                Dispatch(from, Bytes(input).first(length));
        }
        constexpr unsigned Timeout = 15000;
        if (room.Mode == Role::Guest && room.Local < Capacity && now - peers[0].Heard > Timeout)
            Reset();
        if (room.Local == Unassigned)
        {
            if (now >= nextControl)
            {
                std::memcpy(outgoing.data() + HeaderSize, identity.data(), 40);
                if (room.Mode == Role::Discover)
                {
                    // Each round refreshes the results. Keep them visible between retries.
                    Transmit(0, Kind::Discover, 40);
                    if (server.Address == std::array<std::uint8_t, 4>{ 255, 255, 255, 255 })
                        Transmit(0, Kind::Discover, 40, { { 127, 0, 0, 1 }, server.Port });
                }
                else
                {
                    if (!nextControl)
                        peers[0].Heard = now;
                    else if (now - peers[0].Heard >= 5000)
                        room.Error = JoinError::Unanswered;
                    Transmit(0, Kind::Hello, 40);
                }
                nextControl = now + 500;
            }
            return;
        }
        if (room.Mode == Role::Host)
        {
            for (std::uint8_t i = 1; i < Capacity; ++i)
                if (peers[i].ID && now - peers[i].Heard > Timeout)
                {
                    // A working downlink keeps the guest's host timer alive during
                    // an uplink outage. Let it start admission again immediately.
                    Transmit(i, Kind::Bye, 0);
                    Clear(i);
                    nextControl = 0;
                }
        }
        if (!peers[room.Local].Sample)
        {
            peers[room.Local].Sample = true;
            peers[room.Local].Sampled = time;
            peers[room.Local].Pose = sample;
            peers[room.Local].Pose.Name = nickname;
        }
    }

    void Session::EndFrame()
    {
        if (room.Mode == Role::Offline || !IsSampleDue(now))
            return;
        // Advance from the previous deadline. At 45 Hz, restarting the timer
        // on each send would take two frames every time and yield only 22.5 Hz.
        // Drop missed periods after stalls instead of bursting old poses.
        const auto current = now * SampleRate;
        if (!nextSend || current + Tolerance * SampleRate >= nextSend + Period)
            nextSend = current;
        nextSend += Period;
        if (room.Local >= Capacity || !peers[room.Local].Sample)
            return;

        const bool refresh = now >= nextControl;
        for (std::uint8_t i = 0; i < Capacity; ++i)
            if (room.Local != i && peers[i].ID)
                Flush(i, refresh);
        if (refresh)
            nextControl = now + 500;
    }
}
