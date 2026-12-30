#include <multiplayer/protocol/Packet.hpp>
#include <multiplayer/protocol/Screen.hpp>

#include <multiplayer/campaign/Stage.hpp>
#include <multiplayer/protocol/Chat.hpp>
#include <multiplayer/protocol/Mission.hpp>
#include <multiplayer/protocol/Voice.hpp>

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

        /// @param body Complete state payload before any receiver state is changed.
        /// @return Whether the pose can safely enter animation and spatial queries.
        bool ValidPose(Bytes body) noexcept
        {
            if (body[64] > 1 || body[70] > 1 || body[72] > 1 || body[73] > 1 || body[74] > 3 ||
                body[76] > 2 || body[77] > 1 || body[78] > 1 || body[79] > 1)
                return false;
            if ((body[64] && !body[73]) || (body[73] && (!body[72] || !body[69])) ||
                (body[71] && (!body[73] || body[71] != body[69] + 1)) || std::popcount(unsigned(body[68] & Player::Action)) > 1)
                return false;
            // Positive range checks also reject NaNs and infinities. Keep a small
            // tolerance for the title's single-precision camera normalization.
            for (std::size_t offset = 87; offset < 159; offset += sizeof(float))
            {
                const float limit = offset >= 123 && offset < 147 ? 32768.f : 1.001f;
                if (!(std::abs(Read<float>(body, offset)) <= limit))
                    return false;
            }
            const float speed = Read<float>(body, 159);
            return speed >= 0 && speed <= 6.5f && std::abs(Read<float>(body, 163)) <= 180.001f && std::abs(Read<float>(body, 167)) <= 90.001f;
        }

        /// @param type Message kind.
        /// @param body Remaining datagram after the routing header.
        /// @return Whether lengths, record boundaries and counts agree.
        bool IsValid(Kind type, Bytes body)
        {
            switch (type)
            {
            case Kind::Count:
                return false;
            case Kind::Roster:
                return body.size() == RosterSize;
            case Kind::Authority:
                return body.size() == 8 && Read<std::uint32_t>(body, 0) && campaign::ValidStage(body[4], 1) &&
                       body[5] <= 3 && body[6] <= 7 && (!(body[6] & 4) || (body[6] & 2)) && !body[7];
            case Kind::Order:
                if (body.size() != 8 || !Read<std::uint32_t>(body, 0) || body[7])
                    return false;
                if (body[4] == static_cast<std::uint8_t>(Decision::Start))
                    return campaign::ValidStage(body[5], 1) && body[6] <= 3;
                return body[4] >= static_cast<std::uint8_t>(Decision::Retry) && body[4] <= static_cast<std::uint8_t>(Decision::Lobby) && !body[5] && !body[6];
            case Kind::Share:
                return ScreenSignal::Decode(body).has_value();
            case Kind::Playback:
                return body.size() > 5 && Read<std::uint32_t>(body, 0) && Voice::Valid(body.subspan(4));
            case Kind::Radio:
                return Voice::Valid(body);
            case Kind::Arms:
                return body.size() == ArmsSize;
            case Kind::Say:
            case Kind::Chat:
                return Chat::Decode(body, type == Kind::Chat).has_value();
            case Kind::Name:
                return !body.empty() && body.size() < 64 && std::ranges::all_of(body, [](std::uint8_t c)
                {
                    return c >= 32 && c < 127;
                });
            case Kind::Item:
                return body.size() == sizeof(ItemInput) && Read<ItemInput>(body, 0).Valid();
            case Kind::Equipment:
                return body.size() == sizeof(Equipment) && Read<Equipment>(body, 0).Valid();
            case Kind::Press:
                return body.size() == sizeof(Press) && Read<Press>(body, 0).Valid();
            case Kind::Controls: {
                if (body.size() != sizeof(Input))
                    return false;
                const auto input = Read<Input>(body, 0);
                const auto& pad = input.Pad;
                return input.Phase <= Readiness::Active && !input.Reserved[0] && !input.Reserved[1] && !input.Reserved[2] &&
                       std::abs(pad.Strafe) <= 1 && std::abs(pad.Forward) <= 1 && std::abs(pad.Yaw) <= 180 &&
                       std::abs(pad.Pitch) <= 90 && !(pad.Buttons & ~Controls::Known) && std::popcount(unsigned(pad.Buttons & Controls::Actions)) <= 1;
            }
            case Kind::Correction: {
                if (body.size() != sizeof(Feedback))
                    return false;
                const auto published = Read<Feedback>(body, 0);
                return published.Attempt && published.Unit && !(published.Flags & ~Feedback::Known) &&
                       (!(published.Flags & Feedback::AtGate) || published.WaitingUnit()) &&
                       std::abs(published.Yaw) <= 180 && published.Health >= 0 && published.Health <= 1200 &&
                       (published.Placement || !published.Health) && (published.Health || !published.Flags) &&
                       std::ranges::all_of(published.Feet, [](float value)
                {
                    return std::abs(value) < 32768.f;
                });
            }
            case Kind::State:
                return body.size() == StateSize;
            case Kind::NPC:
                if (body.size() < sizeof(Population) || body.size() != sizeof(Population) + NPCSize * Read<Population>(body, 0).Count)
                    return false;
                for (std::size_t offset = sizeof(Population); offset < body.size(); offset += NPCSize)
                    if (!IsFinite(body, offset + 12, 14))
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
        if (type != Kind::World || data.size() < 46)
            return 0;
        switch (static_cast<Operation>(data[8]))
        {
        case Operation::Item:
            return data[11] && IsFinite(data, 22, 3) ? 46 : 0;
        case Operation::Wound:
            return !data[12] && data[11] && data[11] < Capacity && Read<std::uint32_t>(data, 14) &&
                           IsFinite(data, 18, 7) && Read<float>(data, 18) > 0.f
                       ? 46
                       : 0;
        case Operation::Impact:
            // Source route, effect flags, launch tag, contact point and direction.
            return !data[12] && ImpactFlags::Valid(data[11]) && Read<std::uint64_t>(data, 14) && IsFinite(data, 22, 6) ? 46 : 0;
        case Operation::Objective:
            return 46;
        case Operation::Projectile:
            return data.size() >= 138 && IsFinite(data, 26, 5) && IsFinite(data, 58, 20) ? 138 : 0;
        case Operation::Script:
            return !data[12] && data[11] && Read<std::uint64_t>(data, 14) && data[24] < 17 && data[25] == 1 &&
                           data[26] <= 1 && data[27] <= 1
                       ? 46
                       : 0;
        case Operation::Motion:
            return data.size() >= 78 && !data[12] && data[11] <= 3 && Read<std::uint64_t>(data, 14) && data[22] && data[24] <= 1 &&
                           data[25] == 1 && IsFinite(data, 26, 13)
                       ? 78
                       : 0;
        case Operation::Flow: {
            if (data[12])
                return 0;
            constexpr auto size = 4 + MissionResult::Offset + sizeof(MissionResult);
            if (data[11] == MissionResult::Complete)
                return data.size() >= size ? size : 0;
            return 46;
        }
        case Operation::Prop:
        case Operation::Death:
            return IsFinite(data, 26, 5) ? 46 : 0;
        }
        return 0;
    }

    bool Validate(Kind type, Bytes body) noexcept
    {
        return body.size() <= DatagramSize - HeaderSize && IsValid(type, body);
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
        Write(body, 179, player.SampleTime);
        body[181] = player.Gauge.Value;
    }

    bool DecodeState(Bytes body, Player& player, Receipts& receipts) noexcept
    {
        if (body.size() != StateSize || !ValidPose(body))
            return false;
        auto* bytes = reinterpret_cast<std::uint8_t*>(&player);
        std::memcpy(bytes, body.data(), 81);
        player.Name.back() = 0;
        for (auto& c : player.Name)
            if ((c > 0 && c < 32) || static_cast<unsigned char>(c) >= 127)
                c = ' ';
        std::memcpy(bytes + offsetof(Player, View), body.data() + 87, 84);
        receipts.Token = Read<std::uint32_t>(body, 81);
        receipts.Next = Read<std::uint16_t>(body, 85);
        receipts.Shots = Read<std::uint32_t>(body, 171);
        receipts.World = Read<std::uint32_t>(body, 175);
        player.SampleTime = Read<std::uint16_t>(body, 179);
        player.Gauge.Value = body[181];
        return true;
    }
}
