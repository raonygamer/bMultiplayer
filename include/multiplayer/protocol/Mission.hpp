#pragma once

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

    /// BKCO v19 mission baseline. The first version carries no title pointers.
    struct Mission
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
