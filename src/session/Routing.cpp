#include <multiplayer/session/Session.hpp>

#include <multiplayer/campaign/ArmPose.hpp>

#include <algorithm>

namespace multiplayer::session
{
    using namespace protocol;

    namespace
    {
        constexpr std::uint64_t SampleRate = 30; ///< Shared player and NPC updates per second.
        constexpr std::uint64_t Period = 1000;   ///< Milliseconds times SampleRate per update.
        constexpr std::uint64_t Tolerance = 2;   ///< Milliseconds allowed for whole-millisecond timestamps and frame jitter.
    }

    void Session::Apply(const Header& header, Bytes body)
    {
        const auto type = header.Type;
        const std::uint8_t source = header.Route & 15;
        auto& peer = peers[source];
        auto& replication = traffic[source];
        switch (type)
        {
        case Kind::Authority:
        case Kind::Order:
            Manage(header, body);
            break;
        case Kind::Say:
        case Kind::Chat:
            ReceiveChat(header, body);
            break;
        case Kind::Name:
            if (peer.Pose.Name[0])
                return;
            std::copy(body.begin(), body.end(), peer.Pose.Name.begin());
            peer.PoseChanged = true;
            break;
        case Kind::Equipment: {
            const auto state = Read<Equipment>(body, 0);
            if (state.Flags & Equipment::Saved)
                peer.Saved = state;
            else
                peer.Equipment = state;
            break;
        }
        case Kind::Item:
            AcceptItem(source, header.Sequence, Read<ItemInput>(body, 0));
            break;
        case Kind::Press:
            AcceptPress(source, header.Sequence, Read<Press>(body, 0));
            break;
        case Kind::Controls:
            AcceptControls(source, header.Sequence, Read<Input>(body, 0));
            break;
        case Kind::Correction:
            Correct(header.Sequence, Read<Feedback>(body, 0));
            break;
        case Kind::Roster:
        case Kind::Value:
            Control(header, body);
            break;
        case Kind::Arms:
            if (replication.SeenArms && !IsNewer(header.Sequence, replication.ArmSerial))
                return;
            if (room.Mode == Role::Host)
            {
                // The first-person rig supplies only presentation. Never relay
                // joints for an unplaced player, another weapon or another load.
                campaign::ArmPose pose;
                if (!GetPlacement(source) || peer.Pose.Joining || peer.Pose.Down || !peer.Pose.Playing ||
                    !Read<campaign::ArmSample>(body, 0).Decode(peer.Pose, pose))
                    return;
            }
            peer.ArmsChanged = room.Mode == Role::Host;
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
            replication.AcknowledgeRecords(receipts);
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

    bool Session::FlushRoster(std::uint8_t slot)
    {
        const auto recipient = 1 << slot;
        if (!(rosterPending & recipient))
            return true;
        for (unsigned i = 0; i < Capacity; ++i)
            Write(outgoing, i * 4, peers[i].ID);
        if (!Transmit(slot, Kind::Roster, RosterSize))
            return false;
        rosterPending &= ~recipient;
        return true;
    }

    void Session::Flush(std::uint8_t slot)
    {
        auto body = Output(outgoing);
        auto& replication = traffic[slot];
        const auto& local = peers[room.Local].Pose;
        if (room.Mode == Role::Host)
        {
            const auto recipient = 1 << slot;
            if (peers[slot].Notify)
                SendAdministration(slot);
            if (!FlushRoster(slot))
                return;
            for (auto& value : values)
            {
                if (!value.ID || !(value.Pending & recipient))
                    continue;
                Write(body, 0, value.ID);
                Write(body, 4, peers[slot].ID);
                std::copy_n(value.Data.begin(), value.Size, body.begin() + 8);
                if (Transmit(slot, Kind::Value, 8 + value.Size))
                    value.Pending &= ~recipient;
            }
            EncodeState(body, local, replication.GetReceipts());
            Transmit(slot, Kind::State, StateSize);
            if (local.Ready)
                SendFeedback(slot);
        }
        else
            SendControls();
        if (replication.SendArms)
        {
            replication.SendArms = false;
            std::copy(replication.OutgoingArms.begin(), replication.OutgoingArms.end(), body.begin());
            Transmit(slot, Kind::Arms, ArmsSize);
        }
        if (room.Mode != Role::Host)
            return;
        const auto sendRecords = [&](Kind type, const auto& sent, const auto& received)
        {
            const auto size = sent.Pack(body, now);
            if (!size)
                return;
            Write(body, 0, received.GetSequence());
            body[5] = type == Kind::World ? local.Load : 0;
            body[6] = type == Kind::World ? local.LoadLevel : 0;
            body[7] = 0;
            Transmit(slot, type, size);
        };
        sendRecords(Kind::Shots, replication.Outgoing.Shots, replication.Incoming.Shots);
        sendRecords(Kind::World, replication.Outgoing.World, replication.Incoming.World);
        if (const auto size = replication.Mission.Pack(body, replication.BaselineReceipt, local.Load, peers[slot].Pose.Load))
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
                if (changed || sample.Level != local.Pose.Level)
                    ResetAttempt(sample);
                else if (room.Mode == Role::Host)
                {
                    // A streaming handoff preserves every body and inventory.
                    for (auto& peer : peers)
                    {
                        peer.Buttons = {};
                        peer.Count = peer.Cursor = 0;
                        peer.Steps.First = peer.Steps.End;
                        peer.Pose.Waiting = peer.Pose.NextActive = 0;
                        if (peer.Pose.Ready)
                            peer.Pose.Unit = sample.Unit;
                    }
                }
                feedback.reset();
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
            local.Pose.SampleTime = static_cast<std::uint16_t>(now);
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
        UpdateAdmission();
    }

    void Session::EndFrame()
    {
        if (room.Mode == Role::Offline)
            return;
        if (IsSampleDue(now))
            SendSample();
        sharing.Update();
    }

    void Session::SendSample()
    {
        // Advance from the previous deadline. At 45 Hz, restarting the timer
        // on each send would take two frames every time and yield only 22.5 Hz.
        // Drop missed periods after stalls instead of bursting old poses.
        const auto current = now * SampleRate;
        if (!nextSend || current + Tolerance * SampleRate >= nextSend + Period)
            nextSend = current;
        nextSend += Period;
        if (room.Local >= Capacity || !peers[room.Local].Sample)
            return;

        for (std::uint8_t i = 0; i < Capacity; ++i)
            if (room.Local != i && peers[i].Link)
                Flush(i);
        if (room.Mode == Role::Host)
            ReplicatePeers();
    }
}
