#include <multiplayer/session/Replication.hpp>

#include <algorithm>

namespace multiplayer::session
{
    using namespace protocol;

    void Baseline::Set(Bytes data, std::uint32_t identity)
    {
        buffer.assign(data.begin(), data.end());
        token = identity;
    }

    void Baseline::Append(Bytes body, std::uint32_t sequence)
    {
        const auto identity = Read<std::uint32_t>(body, 0);
        const auto length = Read<std::uint32_t>(body, 4);
        const auto index = Read<std::uint16_t>(body, 8);
        if (token && !IsNewer(sequence, serial))
            return;
        if (token != identity)
        {
            if (index != 0)
                return;
            buffer.clear();
            buffer.reserve(length);
            token = identity;
            total = length;
            next = 0;
            ready = false;
        }
        if (index != next || total != length)
            return;
        buffer.insert(buffer.end(), body.begin() + 14, body.end());
        serial = sequence;
        ++next;
        ready = buffer.size() == total;
    }

    std::size_t Baseline::Pack(Output output, Receipts remote, std::uint8_t host, std::uint8_t guest) const noexcept
    {
        const std::uint16_t index = remote.Token == token ? remote.Next : 0;
        const auto offset = index * ChunkSize;
        if (offset >= buffer.size())
            return 0;
        const auto size = std::min(ChunkSize, buffer.size() - offset);
        Write(output, 0, token);
        Write(output, 4, static_cast<std::uint32_t>(buffer.size()));
        Write(output, 8, index);
        Write(output, 10, static_cast<std::uint16_t>(size));
        output[12] = host;
        output[13] = guest;
        std::memcpy(output.data() + 14, buffer.data() + offset, size);
        return size + 14;
    }

    void Baseline::Confirm(Receipts& receipts) const noexcept
    {
        receipts.Token = token;
        receipts.Next = next;
    }

    std::size_t Baseline::Take(Output output) noexcept
    {
        if (!ready)
            return 0;
        if (output.size() >= total)
        {
            std::memcpy(output.data(), buffer.data(), total);
            ready = false;
        }
        return total;
    }

    bool Baseline::Confirmed(const Receipts& receipts) const noexcept
    {
        return token && receipts.Token == token && !buffer.empty() && receipts.Next == (buffer.size() + ChunkSize - 1) / ChunkSize;
    }

    void Baseline::Reset() noexcept
    {
        token = serial = total = next = 0;
        ready = false;
        buffer.clear();
    }

    bool Replication::Send(Stream stream, Bytes data, std::uint32_t identity, std::uint64_t now)
    {
        if (stream == Stream::Arms)
        {
            if (data.size() != OutgoingArms.size())
                return false;
            std::memcpy(OutgoingArms.data(), data.data(), data.size());
            SendArms = true;
            return true;
        }
        if (stream == Stream::Mission)
        {
            if (data.empty() || data.size() > MissionLimit)
                return false;
            Mission.Set(data, identity);
            return true;
        }
        if (stream == Stream::NPC)
        {
            if (data.size() > DatagramSize - HeaderSize - sizeof(Population) || data.size() % NPCSize != 0 || data.empty())
                return false;
            std::memcpy(Actors.data(), data.data(), data.size());
            ActorBytes = data.size();
            return true;
        }
        if ((stream != Stream::Shots && stream != Stream::World) || data.size() > 540 || data.empty())
            return false;
        Buffer record;
        std::memcpy(record.data() + 4, data.data(), data.size());
        Write(record, 0, 0u);
        const auto wire = Bytes(record).first(4 + data.size());
        const auto type = stream == Stream::Shots ? Kind::Shots : Kind::World;
        if (RecordSize(type, wire) != wire.size())
            return false;
        if (type == Kind::Shots)
            return Outgoing.Shots.Push(wire, true, now);

        if (NeedsResync)
            return false;
        // These producers retain a cursor or an outbox. Limit their lead to
        // one batch so a new guest can't crowd out a death or projectile.
        constexpr std::size_t ReplayLimit = 20;
        const auto operation = static_cast<Operation>(wire[8]);
        if ((operation == Operation::Prop || operation == Operation::Motion || operation == Operation::Script || operation == Operation::Item || operation == Operation::Objective) && Outgoing.World.Size() >= ReplayLimit)
            return false;
        if (Outgoing.World.Push(wire, true, now))
            return true;

        // The peer has stopped making progress even through the combat
        // reserve. Re-admit it against a fresh baseline instead of leaving a gap.
        NeedsResync = true;
        return false;
    }

    std::size_t Replication::Receive(Stream stream, Output output, std::uint64_t now) noexcept
    {
        if (stream == Stream::Arms)
        {
            if (!HaveArms)
                return 0;
            if (output.size() >= IncomingArms.size())
            {
                std::memcpy(output.data(), IncomingArms.data(), IncomingArms.size());
                HaveArms = false;
            }
            return IncomingArms.size();
        }
        if (stream == Stream::Mission)
            return Mission.Take(output);
        if (stream == Stream::NPC)
        {
            const auto size = ActorBytes;
            if (size && output.size() >= size)
            {
                std::memcpy(output.data(), Actors.data(), size);
                ActorBytes = 0;
            }
            return size;
        }
        if (stream != Stream::Shots && stream != Stream::World)
            return 0;
        // A pause must not release a backlog of gunfire on the first world step.
        // Age shots on this clock, independently of the sender's clock and retries.
        constexpr std::uint64_t ShotLifetime = 250;
        const auto earliest = stream == Stream::Shots && now > ShotLifetime ? now - ShotLifetime : 0;
        return stream == Stream::Shots ? Incoming.Shots.Take(output, now, earliest) : Incoming.World.Take(output, now);
    }

    void Replication::Accept(Kind type, Bytes body, std::uint64_t now) noexcept
    {
        const auto receive = [&](auto& outgoing, auto& incoming)
        {
            outgoing.Acknowledge(Read<std::uint32_t>(body, 0));
            body = body.subspan(8);
            while (!body.empty())
            {
                const auto length = RecordSize(type, body);
                if (!length)
                    break;
                incoming.Push(body.first(length), false, now);
                body = body.subspan(length);
            }
        };
        if (type == Kind::Shots)
            receive(Outgoing.Shots, Incoming.Shots);
        else if (type == Kind::World)
            receive(Outgoing.World, Incoming.World);
    }

    void Replication::AcknowledgeRecords(Receipts receipts) noexcept
    {
        Outgoing.Shots.Acknowledge(receipts.Shots);
        Outgoing.World.Acknowledge(receipts.World);
    }

    Receipts Replication::GetReceipts() const noexcept
    {
        Receipts receipts = {};
        receipts.Shots = Incoming.Shots.GetSequence();
        receipts.World = Incoming.World.GetSequence();
        Mission.Confirm(receipts);
        return receipts;
    }

    void Replication::Reset() noexcept
    {
        Outgoing.Shots.Reset();
        Outgoing.World.Reset();
        Incoming.Shots.Reset();
        Incoming.World.Reset();
        NeedsResync = false;
        BaselineReceipt = {};
        Mission.Reset();
        SendArms = HaveArms = SeenArms = false;
        ArmSerial = 0;
        ActorBytes = ActorSerial = 0;
    }
}
