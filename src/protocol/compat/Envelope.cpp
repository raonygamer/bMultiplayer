#include <multiplayer/protocol/compat/Envelope.hpp>

#include <foundry/io/BinaryReader.hpp>
#include <foundry/io/BinaryWriter.hpp>
#include <foundry/io/MemoryStream.hpp>

#include <algorithm>
#include <cstring>

namespace multiplayer::protocol::compat
{
    namespace
    {
        constexpr std::uint32_t Marker = 0x364B4C42; ///< BLK6 packed frame.
        constexpr std::size_t Minimum = 64;          ///< Smallest compressible single-message packet.
        constexpr std::uint64_t Lifetime = 2000;     ///< Expiry in milliseconds, measured from the first part.

        /// @param data One aligned logical packet, possibly at an unaligned address.
        /// @param output Storage large enough for a fully populated bit map and all words.
        /// @return Number of occupied bytes.
        std::size_t Pack(Bytes data, std::span<std::uint8_t, Envelope::Packed> output) noexcept
        {
            std::size_t used = (data.size() + 31) / 32;
            std::fill_n(output.data(), used, 0);
            for (std::size_t byte = 0; byte < data.size(); byte += 4)
            {
                std::uint32_t word;
                std::memcpy(&word, data.data() + byte, sizeof(word));
                if (!word)
                    continue;
                output[byte / 32] |= static_cast<std::uint8_t>(1u << ((byte / 4) % 8));
                std::memcpy(output.data() + used, &word, sizeof(word));
                used += 4;
            }
            return used;
        }
    }

    std::span<const Bytes> Encoder::Encode(Bytes packet, std::uint32_t serial, bool compact) noexcept
    {
        if (packet.size() < Envelope::Header || packet.size() > Envelope::MaxPacket)
            return {};
        const bool fits = packet.size() <= Envelope::MaxDatagram;
        if (!fits && packet.size() % 4)
            return {};
        std::array<std::uint8_t, Envelope::Packed> buffer;
        const bool compress = !fits || (compact && packet.size() >= Minimum && packet.size() % 4 == 0);
        const auto size = compress ? Pack(packet, buffer) : 0;
        if (fits && (!compress || size + Envelope::Header >= packet.size()))
        {
            parts[0] = packet;
            return { parts.data(), 1 };
        }

        std::size_t count = 0;
        for (std::size_t offset = 0; offset < size; offset += Envelope::Chunk)
        {
            auto destination = foundry::io::MemoryStream::Writable(storage[count]);
            foundry::io::BinaryWriter writer(destination);
            writer.Write(Marker);
            writer.Write(serial);
            writer.Write(static_cast<std::uint16_t>(size));
            writer.Write(static_cast<std::uint16_t>(packet.size()));
            writer.Write(static_cast<std::uint16_t>(offset));
            writer.Write(std::uint16_t{});
            if (!writer.WriteBytes(Bytes(buffer).subspan(offset, std::min(size - offset, Envelope::Chunk))))
                return {};
            parts[count] = Bytes(storage[count]).first(destination.GetPosition());
            ++count;
        }
        return { parts.data(), count };
    }

    void Decoder::Reset() noexcept
    {
        for (auto& part : pending)
            part.Size = 0;
    }

    Bytes Decoder::Receive(Bytes datagram, std::uint64_t now) noexcept
    {
        if (datagram.size() < Envelope::Header || datagram.size() > Envelope::MaxDatagram)
            return {};
        foundry::io::MemoryStream source(datagram);
        foundry::io::BinaryReader reader(source);
        std::uint32_t marker, serial;
        std::uint16_t size, original, offset, reserved;
        if (!reader.Read(marker))
            return {};
        if (marker != Marker)
            return datagram;
        if (!reader.Read(serial) || !reader.Read(size) || !reader.Read(original) || !reader.Read(offset) || !reader.Read(reserved))
            return {};
        if (reserved || original < Minimum || original > Envelope::MaxPacket || original % 4)
            return {};
        const auto bitmap = (std::size_t(original) + 31) / 32;
        if (size < bitmap || size > bitmap + original || (size - bitmap) % 4 || offset >= size || offset % Envelope::Chunk)
            return {};
        if (original <= Envelope::MaxDatagram && size + Envelope::Header >= original)
            return {};
        const auto bytes = datagram.subspan(Envelope::Header);
        if (bytes.size() != std::min<std::size_t>(size - offset, Envelope::Chunk))
            return {};

        auto& batch = pending[serial % pending.size()];
        if (batch.Size && batch.Serial == serial)
        {
            if (batch.Original != original || batch.Size != size || now - batch.Started > Lifetime)
                return {};
        }
        else
        {
            if (batch.Size && now - batch.Started <= Lifetime && serial - batch.Serial >= 0x80000000u)
                return {};
            batch.Serial = serial;
            batch.Size = size;
            batch.Original = original;
            batch.Started = now;
            batch.Mask = 0;
        }
        const auto part = static_cast<std::uint8_t>(1u << (offset / Envelope::Chunk));
        if (batch.Mask & part)
            return {};
        batch.Mask |= part;
        if (size <= Envelope::Chunk)
            return Expand(bytes, original);

        std::ranges::copy(bytes, batch.Data.begin() + offset);
        const auto count = (size + Envelope::Chunk - 1) / Envelope::Chunk;
        if (batch.Mask != (1u << count) - 1)
            return {};
        return Expand(Bytes(batch.Data).first(size), original);
    }

    Bytes Decoder::Expand(Bytes stream, std::size_t size) noexcept
    {
        const auto words = size / 4;
        const auto bitmap = stream.first((words + 7) / 8);
        if (words % 8 && bitmap.back() >> (words % 8))
            return {};
        auto data = stream.subspan(bitmap.size());
        std::fill_n(decoded.data(), size, 0);
        for (std::size_t i = 0; i < words; ++i)
        {
            if (!(bitmap[i / 8] & (1u << (i % 8))))
                continue;
            if (data.size() < 4)
                return {};
            std::memcpy(decoded.data() + 4 * i, data.data(), 4);
            data = data.subspan(4);
        }
        if (!data.empty())
            return {};
        return Bytes(decoded).first(size);
    }
}
