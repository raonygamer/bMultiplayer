#pragma once

#include <multiplayer/API.hpp>

namespace multiplayer
{
    /// A squad body can use a hostile model when a level lacks allied models.
    /// Its script key identifies its role independently of the model and brain.
    /// @param slot Assigned participant.
    /// @return Reserved script key, or the empty key for an invalid slot.
    constexpr std::array<std::uint32_t, 2> PartnerKey(unsigned slot) noexcept
    {
        if (slot >= Capacity)
            return {};
        return { 0xC0FFEE00u + slot, 0x00C00B0Du };
    }

    /// @param key Character's native script key.
    /// @return Network slot, or Unassigned for ordinary campaign characters.
    constexpr std::uint8_t PartnerSlot(std::array<std::uint32_t, 2> key) noexcept
    {
        const auto slot = key[0] - PartnerKey(0)[0];
        return key[1] == PartnerKey(0)[1] && slot < Capacity ? static_cast<std::uint8_t>(slot) : Unassigned;
    }

    /// @param key Character's native script key.
    /// @return Whether this character represents a remote participant.
    constexpr bool IsPartner(std::array<std::uint32_t, 2> key) noexcept
    {
        return PartnerSlot(key) != Unassigned;
    }

    static_assert(!IsPartner({}) && PartnerSlot(PartnerKey(0)) == 0);
    static_assert(PartnerSlot(PartnerKey(Capacity - 1)) == Capacity - 1 && !IsPartner(PartnerKey(Unassigned)));
}
