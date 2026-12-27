#include <multiplayer/session/Replication.hpp>

#include <algorithm>

namespace multiplayer::session
{
    using namespace protocol;

    void Records::Record::Copy(Output output, std::uint64_t now) const noexcept
    {
        std::memcpy(output.data(), Data.data() + 4, Size - 4);
        // Only projectile records have this length. Recompute from the original
        // age on each retransmission so that retry intervals are counted once.
        if (Size == 138 && Data[8] == 3 && now > Queued)
        {
            const auto delay = std::min<std::uint64_t>(now - Queued, 65535);
            const auto age = Read<std::uint16_t>(Data, 48) + delay;
            Write(output, 44, static_cast<std::uint16_t>(std::min<std::uint64_t>(age, 65535)));
        }
    }

    bool Records::Push(Bytes data, bool assign, std::uint64_t now) noexcept
    {
        if (count == entries.size() || data.size() > entries.front().Data.size() || data.size() < 4)
            return false;
        if (!assign && Read<std::uint32_t>(data, 0) != last + 1)
            return false;
        auto& record = entries[(first + count) % entries.size()];
        record.Size = data.size();
        record.Queued = now;
        std::memcpy(record.Data.data(), data.data(), data.size());
        Write(record.Data, 0, ++last);
        ++count;
        return true;
    }

    void Records::Acknowledge(std::uint32_t sequence) noexcept
    {
        if (IsNewer(sequence, last))
            return;
        while (count && !IsNewer(last - static_cast<std::uint32_t>(count) + 1, sequence))
        {
            first = (first + 1) % entries.size();
            --count;
        }
    }

    std::size_t Records::Pack(Output output, std::uint64_t now) const noexcept
    {
        std::size_t size = 8;
        const auto available = std::min(output.size(), BatchLimit - HeaderSize);
        if (available < size)
            return 0;
        output[4] = 0;
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& entry = entries[(first + i) % entries.size()];
            if (entry.Size > available - size)
                break;
            Write(output, size, Read<std::uint32_t>(entry.Data, 0));
            entry.Copy(output.subspan(size + 4), now);
            size += entry.Size;
            ++output[4];
        }
        return output[4] ? size : 0;
    }

    std::size_t Records::Take(Output output, std::uint64_t now, std::uint64_t earliest) noexcept
    {
        while (count && entries[first].Queued < earliest)
        {
            first = (first + 1) % entries.size();
            --count;
        }
        if (!count)
            return 0;
        const auto& record = entries[first];
        const auto size = record.Size - 4;
        if (output.size() >= size)
        {
            record.Copy(output, now);
            first = (first + 1) % entries.size();
            --count;
        }
        return size;
    }

    void Records::Reset() noexcept
    {
        first = count = last = 0;
    }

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
        auto& queue = Outgoing[static_cast<unsigned>(stream)];
        // A scenery catch-up may span hundreds of records. Keep space for
        // live combat, objectives and mission control while it drains.
        if (type == Kind::World && wire.size() > 8 && wire[8] == 2 && queue.Available() <= 12)
            return false;
        return RecordSize(type, wire) == wire.size() && queue.Push(wire, true, now);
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
        return Incoming[static_cast<unsigned>(stream)].Take(output, now, earliest);
    }

    void Replication::Accept(Kind type, Bytes body, std::uint64_t now) noexcept
    {
        const unsigned index = type == Kind::Shots ? 0 : 1;
        Outgoing[index].Acknowledge(Read<std::uint32_t>(body, 0));
        body = body.subspan(8);
        while (!body.empty())
        {
            const auto length = RecordSize(type, body);
            if (!length)
                break;
            Incoming[index].Push(body.first(length), false, now);
            body = body.subspan(length);
        }
    }

    void Replication::Acknowledge(Receipts receipts) noexcept
    {
        Outgoing[0].Acknowledge(receipts.Shots);
        Outgoing[1].Acknowledge(receipts.World);
        Remote = receipts;
    }

    Receipts Replication::GetReceipts() const noexcept
    {
        Receipts receipts = {};
        receipts.Shots = Incoming[0].GetSequence();
        receipts.World = Incoming[1].GetSequence();
        Mission.Confirm(receipts);
        return receipts;
    }

    void Replication::Reset() noexcept
    {
        for (auto& queue : Outgoing)
            queue.Reset();
        for (auto& queue : Incoming)
            queue.Reset();
        Remote = {};
        Mission.Reset();
        SendArms = HaveArms = SeenArms = false;
        ArmSerial = 0;
        ActorBytes = ActorSerial = 0;
    }
}
