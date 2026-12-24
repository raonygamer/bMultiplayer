#pragma once

#include <multiplayer/protocol/Packet.hpp>

#include <algorithm>

namespace multiplayer::protocol
{
    /// One host value per resident unit. Entries index a sorted list of shared one-shot script keys.
    struct AreaSequence
    {
        /// One channel for odd units and one for even units. BLACK has two adjacent units in memory.
        /// @param unit One-based campaign unit.
        /// @return Channel for this unit.
        static constexpr std::uint32_t Channel(unsigned unit) noexcept
        {
            return 0x41524500u | (unit & 1u);
        }

        static constexpr std::size_t Limit = MaxValue - 8; ///< Entries after the eight-byte header.
        std::uint8_t Version = 1;                          ///< First layout of the unit history.
        std::uint8_t Level = 0;                            ///< Campaign level.
        std::uint8_t Load = 0;                             ///< Host mission generation.
        std::uint8_t Unit = 0;                             ///< Resident unit.
        std::uint32_t Table = 0;                           ///< Check that both copies have the same ordered keys.
        std::array<std::uint8_t, Limit> Indices = {};      ///< Order in which the host fired these areas.

        /// @param count Populated indices.
        /// @return Header and populated prefix, or an empty view for an invalid count.
        Bytes Encode(std::size_t count) const noexcept
        {
            if (count > Limit)
                return {};
            return { reinterpret_cast<const std::uint8_t*>(this), offsetof(AreaSequence, Indices) + count };
        }

        /// @param data Incoming host value.
        /// @param entries Number of eligible areas on this copy.
        /// @param applied Already handled prefix, retained in Indices.
        /// @return The next ordered indices for this unit, with no rewinds or duplicate dispatch.
        Bytes Pending(Bytes data, std::size_t entries, std::size_t applied) const noexcept
        {
            if (applied >= entries || entries > Limit || data.size() > offsetof(AreaSequence, Indices) + entries)
                return {};
            const auto known = Encode(applied);
            if (data.size() <= known.size() || !std::ranges::equal(known, data.first(known.size())))
                return {};
            std::array<bool, Limit> seen = {};
            for (auto index : data.subspan(offsetof(AreaSequence, Indices)))
            {
                if (index >= entries || seen[index])
                    return {};
                seen[index] = true;
            }
            return data.subspan(known.size());
        }
    };

    static_assert(offsetof(AreaSequence, Indices) == 8 && sizeof(AreaSequence) == MaxValue);
}
