#include <multiplayer/protocol/Mission.hpp>
#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::protocol
{
    namespace
    {
        /// Prefix of the mission stream. All integer fields are little endian.
        struct Prefix
        {
            std::uint32_t Version;              ///< Layout identifier.
            std::uint32_t Rows;                 ///< Full rows after the header.
            std::uint32_t Actions;              ///< Keys following the rows.
            std::uint32_t Pickups;              ///< Final keys.
            std::array<std::uint8_t, 8> Scores; ///< Mission counters.
        };

        static_assert(sizeof(Prefix) == 24 && sizeof(MissionRow) == 16);

        /// @param rows Complete objective table.
        /// @return Whether every row is distinct and in the game's range.
        bool Valid(std::span<const MissionRow> rows)
        {
            std::set<std::uint64_t> seen;
            for (const auto& row : rows)
                if (row.Progress > 256 || row.State > 3 || !seen.insert(row.ID).second)
                    return false;
            return true;
        }
    }

    std::vector<std::uint8_t> Mission::Encode() const
    {
        if (Rows.size() > Limit || Actions.size() > Limit || Pickups.size() > Limit || Actions.contains(0) || Pickups.contains(0) || !Valid(Rows))
            return {};
        const Prefix header{ 1, static_cast<std::uint32_t>(Rows.size()), static_cast<std::uint32_t>(Actions.size()), static_cast<std::uint32_t>(Pickups.size()), Scores };
        std::vector<std::uint8_t> result(sizeof(header) + Rows.size() * sizeof(MissionRow) + (Actions.size() + Pickups.size()) * sizeof(std::uint64_t));
        Write(result, 0, header);
        std::size_t offset = sizeof(header);
        for (const auto& row : Rows)
        {
            Write(result, offset, row);
            offset += sizeof(row);
        }
        for (const auto* keys : { &Actions, &Pickups })
            for (const auto id : *keys)
            {
                Write(result, offset, id);
                offset += sizeof(id);
            }
        return result;
    }

    std::optional<Mission> Mission::Decode(Bytes data)
    {
        if (data.size() < sizeof(Prefix))
            return {};
        const auto header = Read<Prefix>(data, 0);
        if (header.Version != 1 || header.Rows > Limit || header.Actions > Limit || header.Pickups > Limit ||
            data.size() != sizeof(header) + header.Rows * sizeof(MissionRow) + (header.Actions + header.Pickups) * sizeof(std::uint64_t))
            return {};

        Mission result = {};
        result.Scores = header.Scores;
        result.Rows.reserve(header.Rows);
        std::size_t offset = sizeof(header);
        for (unsigned i = 0; i < header.Rows; ++i)
        {
            result.Rows.push_back(Read<MissionRow>(data, offset));
            offset += sizeof(MissionRow);
        }
        if (!Valid(result.Rows))
            return {};

        for (const auto& [keys, count] : { std::pair{ &result.Actions, header.Actions }, std::pair{ &result.Pickups, header.Pickups } })
            for (unsigned i = 0; i < count; ++i)
            {
                const auto id = Read<std::uint64_t>(data, offset);
                if (!id || !keys->insert(id).second)
                    return {};
                offset += sizeof(id);
            }
        return result;
    }
}
