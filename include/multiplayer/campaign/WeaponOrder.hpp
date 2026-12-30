#pragma once

#include <multiplayer/protocol/Equipment.hpp>

#include <array>
#include <bit>
#include <cstdint>
#include <span>

namespace multiplayer::campaign
{
    /// The server supplies ownership and selection. The native checkpoint can only break ties for switch order.
    class WeaponOrder
    {
    public:
        /// @param state Validated private issue for this participant.
        /// @param native Definition numbers saved by BLACK, in draw order. Unknown entries are ignored.
        constexpr WeaponOrder(const protocol::Equipment& state, std::array<std::uint8_t, 2> native) noexcept
        {
            auto remaining = state.Weapons & protocol::Equipment::Catalog;
            const auto take = [&](unsigned id)
            {
                if (id < order.size() && (remaining & (1u << id)))
                {
                    order[count++] = static_cast<std::uint8_t>(id);
                    remaining &= ~(1u << id);
                }
            };
            if (state.Selected)
                take(state.Selected - 1u);
            for (const auto id : native)
                take(id);
            while (remaining)
                take(std::countr_zero(remaining));
        }

        /// @return Issued weapons, with each definition represented exactly once.
        constexpr auto Weapons() const noexcept
        {
            return std::span(order).first(count);
        }

    private:
        std::array<std::uint8_t, protocol::Equipment::WeaponCount> order = {}; ///< Equipped first, then waiting definitions.
        unsigned count = 0;                                                    ///< Number of populated slots.
    };
}
