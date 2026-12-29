#include <multiplayer/protocol/compat/Title.hpp>

#include <foundry/io/BinaryReader.hpp>
#include <foundry/io/BinaryWriter.hpp>
#include <foundry/io/MemoryStream.hpp>

#include <algorithm>

namespace multiplayer::protocol::compat
{
    namespace
    {
        constexpr std::uint32_t Open = 1u << 4;        ///< Lobby readiness.
        constexpr std::uint32_t Request = 1u << 5;     ///< Start request, owner to guest.
        constexpr std::uint32_t Accepted = 1u << 6;    ///< Page acknowledgment, guest to owner.
        constexpr std::uint32_t Fire = 1u << 7;        ///< Friendly fire.
        constexpr std::uint32_t Silver = 1u << 23;     ///< Silver weapon set.
        constexpr std::uint32_t Configured = 1u << 28; ///< Skill and capacity present.
        constexpr std::uint32_t Packed = 1u << 29;     ///< Compact delivery supported.
    }

    std::optional<Title> Title::Read(Bytes packet, const Listing& room) noexcept
    {
        if (packet.size() != Envelope::MaxPacket)
            return {};
        foundry::io::MemoryStream stream(packet);
        foundry::io::BinaryReader reader(stream);
        std::uint32_t tag, number, sequence, flags, build;
        if (!reader.Read(tag) || tag != Tag || !reader.Read(number) || number != room.Room || !reader.Read(sequence) || sequence)
            return {};
        stream.Take(MembersOffset - stream.GetPosition());
        if (!reader.Read(flags) || !(flags & Configured) || (flags & (Accepted | 0xC0000000u)))
            return {};
        stream.Take(StampsOffset - stream.GetPosition());
        if (!reader.Read(build) || build != Fingerprint)
            return {};

        Title result;
        result.Members = flags & 15;
        result.Ready = (flags & Open) != 0;
        result.Start = (flags & Request) != 0;
        result.Compact = (flags & Packed) != 0;
        result.Page = (flags >> 8) & 255;
        result.Rules.Capacity = 2 + ((flags >> 26) & 3);
        result.Rules.Skill = (flags >> 24) & 3;
        result.Rules.Lives = (flags >> 16) & 127;
        result.Rules.Silver = (flags & Silver) != 0;
        result.Rules.FriendlyFire = (flags & Fire) != 0;
        if (!result.Page || result.Page > Listing::Levels.size() || (result.Start && !result.Ready) ||
            result.Rules.Capacity != room.Rules.Capacity || result.Rules.Lives > 99 ||
            !(result.Members & 1) || (result.Members >> result.Rules.Capacity))
            return {};
        return result;
    }

    Bytes Title::Write(std::span<std::uint8_t, Envelope::MaxPacket> output, std::uint32_t room, Identity identity, bool ready, bool launch) const noexcept
    {
        if (!identity.Valid() || room < 100000000 || room > 999999999 || (ready && !Ready) ||
            (launch && (!ready || !Start || !Page || Page > Listing::Levels.size())) || !(Members & 1) || Members > 15)
            return {};
        std::uint32_t flags = Packed | Members;
        if (ready)
            flags |= Open;
        if (launch)
            flags |= Accepted | (static_cast<std::uint32_t>(Page) << 8);

        std::ranges::fill(output, 0);
        auto stream = foundry::io::MemoryStream::Writable(output);
        foundry::io::BinaryWriter writer(stream);
        writer.Write(Tag);
        writer.Write(room);
        stream.Take(MembersOffset - stream.GetPosition());
        writer.Write(flags);
        stream.Take(StampsOffset - stream.GetPosition());
        writer.Write(Fingerprint);
        writer.Write(std::uint32_t{});
        writer.Write(identity.Session);
        writer.Write(identity.Member);
        return stream.IsValid() ? Bytes(output) : Bytes{};
    }
}
