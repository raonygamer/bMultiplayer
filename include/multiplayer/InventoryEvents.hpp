#pragma once

#include <foundry/black/Inventory.hpp>
#include <foundry/events/Event.hpp>

namespace multiplayer
{
    /// Runs on the title thread once a weapon has left the player's inventory.
    /// A mod owning additional slots may promote a waiting weapon into the empty slot.
    class WeaponRemoved final : public foundry::events::EventOf<WeaponRemoved>
    {
    public:
        static constexpr std::string_view Name = "bmultiplayer.weapon.removed"; ///< Native mod event name.

        /// @param inventory Live slots after the weapon has been released.
        /// @param slot Vacated slot.
        WeaponRemoved(black::Inventory& inventory, std::size_t slot) noexcept :
            Carried(inventory),
            Slot(slot)
        {
        }

        black::Inventory& Carried; ///< Borrowed for the duration of the event.
        std::size_t Slot;          ///< Index of the newly empty slot.
    };
}
