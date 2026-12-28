#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Transfer.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/PickupManager.hpp>

namespace multiplayer::campaign
{
    /// Native inventory operations for a voluntary drop. Never retains a weapon pointer across a frame.
    struct MULTIPLAYER_API Supplies
    {
        /// @param body Current local player.
        /// @param item Selection from a recent inventory snapshot.
        /// @return A fixed-size transferable stack, or no value if it cannot be dropped.
        static std::optional<Item> Select(const black::Character& body, Item item) noexcept;
        /// @param player Current owner, after any pending animation finished.
        /// @param item Exact stack approved for the drop.
        /// @return Whether the stack was still present and has now been removed.
        static bool Give(black::Character& player, Item item);
        /// @param manager Active native pickup pool.
        /// @param parcel Server-supplied catalog entry.
        /// @return Whether the definition exists and its quantity is physically possible.
        static bool Valid(const black::PickupManager& manager, const Parcel& parcel) noexcept;
        /// Native allocation requires both a free slot and completed retirement.
        enum class Space
        {
            Ready,    ///< At least one slot is usable now.
            Retiring, ///< A removal is still in progress.
            Full      ///< All slots are in use.
        };

        /// @param manager Live native pool.
        /// @return Whether a safe spawn is possible without invoking BLACK's own eviction policy.
        static Space Availability(const black::PickupManager& manager) noexcept;
        /// @param manager Active native pickup pool.
        /// @param parcel World item to create. The host records the initial physical position here.
        /// @param owner Authoritative thrower on the host, null for a guest replica.
        /// @return Its native slot index, or no value on failure.
        static std::optional<std::size_t> Place(black::PickupManager& manager, Parcel& parcel, const Player* owner);
        /// @param manager Active native pickup pool.
        /// @param body Local character.
        /// @param pickup Contact under consideration.
        /// @return Whether asking for this pickup could change the player's equipment.
        static bool CanTake(const black::PickupManager& manager, const black::Character& body, const black::Pickup& pickup) noexcept;
    };
}
