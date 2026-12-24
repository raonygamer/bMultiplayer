#pragma once

#include <array>

namespace multiplayer::campaign
{
    /// @param level Disc level number. Index two is unused.
    /// @param stage One-based starting stage or current unit.
    /// @return Whether the unit exists on both the US and EU discs.
    constexpr bool ValidStage(unsigned level, unsigned stage) noexcept
    {
        /// Last contiguous Unit_XX.bin in each level.
        constexpr std::array<unsigned, 9> Units = { 1, 5, 0, 5, 7, 7, 7, 3, 7 };
        return level < Units.size() && stage && stage <= Units[level];
    }
}
