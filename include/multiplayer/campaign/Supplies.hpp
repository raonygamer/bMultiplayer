#pragma once

#include <multiplayer/campaign/Transfer.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/PickupManager.hpp>

namespace multiplayer::campaign
{
    /// Native inventory operations for a voluntary drop. Never retains a weapon pointer across a frame.
    struct Supplies
    {
        /// @param body Current local player.
        /// @param item Selection from a recent inventory snapshot.
        /// @return A fixed-size transferable stack, or no value if it cannot be dropped.
        static std::optional<Item> Select(black::Character& body, Item item);
        /// @param player Current owner, after any pending animation finished.
        /// @param item Exact stack approved for the drop.
        /// @return Whether the stack was still present and has now been removed.
        static bool Give(black::Character& player, Item item);
        /// @param world Loaded and settled world.
        /// @param player Authoritative view and feet of the player who requested a drop.
        /// @return A point on reachable ground in front of the player.
        static Vector Ground(black::World& world, const Player& player);
        /// @param manager Active native pickup pool.
        /// @param parcel Server-supplied catalog entry.
        /// @return Whether the definition exists and its quantity is physically possible.
        static bool Valid(const black::PickupManager& manager, const Parcel& parcel) noexcept;
        /// @param manager Active native pickup pool.
        /// @param parcel World item to create.
        /// @return Its native slot index, or no value on failure.
        static std::optional<std::size_t> Place(black::PickupManager& manager, const Parcel& parcel);
        /// @param manager Active native pickup pool.
        /// @param body Local character.
        /// @param pickup Contact under consideration.
        /// @return Whether asking for this pickup could change the player's equipment.
        static bool CanTake(const black::PickupManager& manager, const black::Character& body, const black::Pickup& pickup) noexcept;
    };
}
