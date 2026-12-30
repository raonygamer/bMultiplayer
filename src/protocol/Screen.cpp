#include <multiplayer/protocol/Screen.hpp>

#include <algorithm>

namespace multiplayer::protocol
{
    void ScreenSignal::Encode(Output output) const noexcept
    {
        Write(output, 0, Stream);
        Write(output, 4, Source);
        Write(output, 8, Watching);
        Write(output, 12, static_cast<std::uint16_t>(Quality.Height));
        output[14] = static_cast<std::uint8_t>(Quality.Rate);
        output[15] = Flags;
    }

    std::optional<ScreenSignal> ScreenSignal::Decode(Bytes body) noexcept
    {
        if (body.size() != Size)
            return {};
        const int height = Read<std::uint16_t>(body, 12);
        const ScreenSignal value = { Read<std::uint32_t>(body, 0), Read<std::uint32_t>(body, 4), Read<std::uint32_t>(body, 8), { height * 16 / 9, height, body[14] }, body[15] };
        if (!value.Quality.IsValid() || (value.Flags & ~(Audio | Video | Refresh | Sound)) ||
            (!value.Stream && (value.Flags & Sound)) || ((value.Flags & Refresh) && !(value.Flags & Video)) ||
            bool(value.Source) != bool(value.Watching) || bool(value.Watching) != bool(value.Flags & (Video | Audio)))
            return {};
        return value;
    }

    bool ScreenSignal::Accepts(std::uint32_t id, std::uint32_t stream, std::uint8_t track) const noexcept
    {
        return stream && Source == id && Watching == stream && (Flags & track);
    }

    bool ScreenPicture::IsValid() const noexcept
    {
        return Sender && Recipient && Sender != Recipient && Stream && (Route & 15) < Capacity && (Route >> 4) < Capacity &&
               (Route & 15) != (Route >> 4) && Total <= Limit && Offset < Total && Offset % Chunk == 0 &&
               Data.size() == std::min<std::size_t>(Chunk, Total - Offset);
    }

    bool ScreenPicture::ReadPayload(Reader& reader)
    {
        if (!reader.Read(Route) || !reader.Read(Sender) || !reader.Read(Recipient) || !reader.Read(Stream) ||
            !reader.Read(Serial) || !reader.Read(Total) || !reader.Read(Offset) || !reader.Read(Key) || reader.GetRemaining() > Chunk)
            return false;
        const auto payload = Output(storage).first(reader.GetRemaining());
        Data = payload;
        return IsValid() && reader.ReadBytes(payload);
    }

    bool ScreenPicture::WritePayload(Writer& writer) const
    {
        return IsValid() && writer.Write(Route) && writer.Write(Sender) && writer.Write(Recipient) && writer.Write(Stream) &&
               writer.Write(Serial) && writer.Write(Total) && writer.Write(Offset) && writer.Write(Key) && writer.WriteBytes(Data);
    }
}
