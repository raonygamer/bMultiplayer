#include <multiplayer/session/RecordQueue.hpp>

#include <algorithm>

namespace multiplayer::session
{
    using namespace protocol;

    template <Kind Type>
    void RecordQueue<Type>::Record::Copy(Output output, std::uint64_t now) const noexcept
    {
        std::memcpy(output.data(), Data.data() + 4, Size - 4);
        // Only projectile records have this length. Recompute from the original
        // age on each retransmission so that retry intervals are counted once.
        if (Type == Kind::World && Size == Width && Data[8] == static_cast<std::uint8_t>(Operation::Projectile) && now > Queued)
        {
            const auto delay = std::min<std::uint64_t>(now - Queued, 65535);
            const auto age = Read<std::uint16_t>(Data, 48) + delay;
            Write(output, 44, static_cast<std::uint16_t>(std::min<std::uint64_t>(age, 65535)));
        }
    }

    template <Kind Type>
    bool RecordQueue<Type>::Push(Bytes data, bool assign, std::uint64_t now) noexcept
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

    template <Kind Type>
    void RecordQueue<Type>::Acknowledge(std::uint32_t sequence) noexcept
    {
        // Only a receipt within this queue can retire records. Unsigned
        // distance keeps that interval well defined across serial wrap.
        const auto remaining = last - sequence;
        if (remaining >= count)
            return;
        first = (first + count - remaining) % entries.size();
        count = remaining;
    }

    template <Kind Type>
    std::size_t RecordQueue<Type>::Pack(Output output, std::uint64_t now) const noexcept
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

    template <Kind Type>
    std::size_t RecordQueue<Type>::Take(Output output, std::uint64_t now, std::uint64_t earliest) noexcept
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

    template <Kind Type>
    void RecordQueue<Type>::Reset() noexcept
    {
        first = count = last = 0;
    }

    template class RecordQueue<Kind::Shots>;
    template class RecordQueue<Kind::World>;
}
