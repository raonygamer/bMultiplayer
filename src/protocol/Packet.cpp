#include <multiplayer/protocol/Packet.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::protocol
{
    namespace
    {
        /// @param data Complete validated range of consecutive floats.
        /// @param start First scalar.
        /// @param count Number of scalars.
        /// @return Whether every value is finite.
        bool IsFinite(Bytes data, std::size_t start, unsigned count)
        {
            for (unsigned i = 0; i < count; ++i)
                if (!std::isfinite(Read<float>(data, start + i * 4)))
                    return false;
            return true;
        }

        /// @param type Message kind.
        /// @param body Remaining datagram after the routing header.
        /// @return Whether lengths, record boundaries and counts agree.
        bool IsValid(Kind type, Bytes body)
        {
            switch (type)
            {
            case Kind::Hello:
            case Kind::Discover:
                return body.size() == 40;
            case Kind::Offer:
                return body.size() == 105;
            case Kind::Welcome:
            case Kind::Full:
            case Kind::Bye:
                return body.empty();
            case Kind::Roster:
                return body.size() == 33 && (body[32] & 1);
            case Kind::Arms:
                return body.size() == ArmsSize;
            case Kind::State:
                return body.size() == StateSize;
            case Kind::NPC:
                if (body.size() < sizeof(Population) || body.size() != sizeof(Population) + NPCSize * Read<Population>(body, 0).Count)
                    return false;
                for (std::size_t offset = sizeof(Population); offset < body.size(); offset += NPCSize)
                    if (!IsFinite(body, offset + 12, 15))
                        return false;
                return true;
            case Kind::Shots:
            case Kind::World: {
                if (body.size() < 8)
                    return false;
                const auto count = body[4];
                body = body.subspan(8);
                for (unsigned i = 0; i < count; ++i)
                {
                    const auto length = RecordSize(type, body);
                    if (!length)
                        return false;
                    body = body.subspan(length);
                }
                return body.empty();
            }
            case Kind::Mission: {
                if (body.size() <= 14 || !Read<std::uint32_t>(body, 0))
                    return false;
                const auto total = Read<std::uint32_t>(body, 4);
                const auto offset = Read<std::uint16_t>(body, 8) * ChunkSize;
                return total <= MissionLimit && offset < total && body.size() == 14 + std::min(ChunkSize, total - offset) &&
                       Read<std::uint16_t>(body, 10) == body.size() - 14;
            }
            case Kind::Value:
                return body.size() >= 8 && body.size() <= 8 + MaxValue && Read<std::uint32_t>(body, 0) != 0;
            }
            return false;
        }
    }

    std::size_t RecordSize(Kind type, Bytes data) noexcept
    {
        if (type == Kind::Shots)
        {
            if (data.size() < 32 || !data[11] || data[11] > 16)
                return 0;
            const std::size_t length = 32 + 32 * data[11];
            return data.size() >= length && IsFinite(data, 20, 2) && IsFinite(data, 32, 8 * data[11]) ? length : 0;
        }
        if (type != Kind::World || data.size() < 46 || data[8] < 1 || data[8] > 9)
            return 0;
        // After the item identity come three floats, then compact quantity and routing fields.
        if (data[8] == 9)
            return data[11] && IsFinite(data, 22, 3) ? 46 : 0;
        // Projectile impact is host-only. Three bits identify the shooter, two select
        // effects, then a launch tag, contact point and direction.
        if (data[8] == 8)
            return !data[12] && !(data[11] & 0xE0) && Read<std::uint64_t>(data, 14) && IsFinite(data, 22, 6) ? 46 : 0;
        // Crossing carries a key at byte 14 and two consecutive world-space points.
        if (data[8] == 7)
            return data[11] && Read<std::uint64_t>(data, 14) && IsFinite(data, 22, 6) ? 46 : 0;
        // A strike carries four direction lanes. The last word stamps the
        // target participant and can contain any 32-bit pattern.
        if (data[8] == 4)
            return IsFinite(data, 26, 4) ? 46 : 0;
        if (data[8] != 6 && !IsFinite(data, 26, 5))
            return 0;
        if (data[8] == 3)
            return data.size() >= 138 && IsFinite(data, 58, 20) ? 138 : 0;
        return 46;
    }

    std::optional<Header> Decode(Bytes packet) noexcept
    {
        if (packet.size() < HeaderSize || packet.size() > DatagramSize)
            return {};
        const auto header = Read<Header>(packet, 0);
        if (header.Signature != Magic || header.Revision != Version || !header.Session || !IsValid(header.Type, packet.subspan(HeaderSize)))
            return {};
        return header;
    }

    // The wire puts the first float at byte 87. Keep all host-side loads aligned.
    static_assert(offsetof(Player, Weapon) == 80 && offsetof(Player, Pitch) - offsetof(Player, View) == 80);

    void EncodeState(Output body, const Player& player, Receipts receipts) noexcept
    {
        const auto* bytes = reinterpret_cast<const std::uint8_t*>(&player);
        std::memcpy(body.data(), bytes, 81);
        Write(body, 81, receipts.Token);
        Write(body, 85, receipts.Next);
        std::memcpy(body.data() + 87, bytes + offsetof(Player, View), 84);
        Write(body, 171, receipts.Shots);
        Write(body, 175, receipts.World);
    }

    bool DecodeState(Bytes body, Player& player, Receipts& receipts) noexcept
    {
        if (body.size() != StateSize || body[64] > 1 || body[72] > 1 || body[73] > 1 || body[76] > 2 || body[77] > 1 || body[78] > 1 || body[79] > 1 || !IsFinite(body, 87, 21))
            return false;
        const float speed = Read<float>(body, 159);
        if (speed < 0 || speed > 15)
            return false;
        auto* bytes = reinterpret_cast<std::uint8_t*>(&player);
        std::memcpy(bytes, body.data(), 81);
        player.Name.back() = 0;
        for (auto& c : player.Name)
            if (c > 0 && c < 32)
                c = ' ';
        std::memcpy(bytes + offsetof(Player, View), body.data() + 87, 84);
        receipts.Token = Read<std::uint32_t>(body, 81);
        receipts.Next = Read<std::uint16_t>(body, 85);
        receipts.Shots = Read<std::uint32_t>(body, 171);
        receipts.World = Read<std::uint32_t>(body, 175);
        return true;
    }
}
