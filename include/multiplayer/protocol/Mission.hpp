#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <optional>
#include <set>
#include <vector>

namespace multiplayer::protocol
{
    /// One script objective, independent of the local row order.
    struct MissionRow
    {
        std::uint64_t ID;       ///< Objective definition key.
        std::uint32_t Progress; ///< Actions completed.
        std::uint32_t State;    ///< BLACK objective state.
    };

    /// Objective totals attached to an authoritative mission completion.
    /// The older flow command leaves the extension zeroed.
    struct MissionReport
    {
        std::uint8_t Version = 0;                ///< One when the host supplied the final totals.
        std::array<std::uint8_t, 7> Counts = {}; ///< Primary clear flag followed by six signed counters.

        /// @return True for a known format and counts BLACK can display.
        bool Valid() const noexcept
        {
            if (Version != 1 || Counts[0] > 1)
                return false;
            for (const auto value : Counts)
                if (value > 127)
                    return false;
            return true;
        }
    };

    static_assert(sizeof(MissionReport) == 8);

    /// BKCO v19 mission baseline. The first version carries no title pointers.
    struct MULTIPLAYER_API Mission
    {
        static constexpr std::size_t Limit = 4096; ///< Maximum entries per table.
        std::array<std::uint8_t, 8> Scores = {};   ///< Mission statistics.
        std::vector<MissionRow> Rows;              ///< Objective states.
        std::set<std::uint64_t> Actions;           ///< Already counted script actions.
        std::set<std::uint64_t> Pickups;           ///< Removed collection objects.

        /// @return A complete baseline or an empty buffer on invalid state.
        std::vector<std::uint8_t> Encode() const;

        /// @param data Reassembled baseline.
        /// @return Validated tables, or no result if any record is invalid.
        static std::optional<Mission> Decode(Bytes data);
    };
}
