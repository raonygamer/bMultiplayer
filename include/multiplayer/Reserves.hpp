#pragma once

#include <multiplayer/Rules.hpp>

#include <cstddef>
#include <limits>

namespace multiplayer
{
    /// @param kind Index of this weapon's ammunition pool.
    /// @param size Number of rounds in a full magazine.
    /// @param ammo Player's reserve counts.
    /// @return Whether supplying one magazine increases a valid reserve.
    constexpr bool NeedsRefill(std::size_t kind, std::uint32_t size, std::span<const std::uint16_t> ammo) noexcept
    {
        return kind < ammo.size() && size <= std::numeric_limits<std::uint16_t>::max() && ammo[kind] < size;
    }
}

/// Supplies the campaign's ammunition defaults without changing the equipped finish.
/// The room can override the local player. No callbacks or pointers cross module lifetimes.
/// @param player Local campaign or synchronized reward decision.
/// @param soldiers Native AI reward decision before any texture replacement.
extern "C" MULTIPLAYER_API void MultiplayerSetReserveDefaults(multiplayer::RuleMode player, multiplayer::RuleMode soldiers) noexcept;
