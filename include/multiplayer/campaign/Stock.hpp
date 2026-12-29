#pragma once

#include <multiplayer/campaign/Inventory.hpp>

#include <array>
#include <optional>

namespace multiplayer::campaign
{
    /// Quantities resolved by the host before reserving a pickup.
    struct Collection
    {
        Item Gain;                   ///< Quantity that fits in the inventory.
        std::optional<Item> Replace; ///< Gun the player must leave behind when all slots are full.
        std::uint16_t Left = 0;      ///< Rounds that do not fit.
        std::uint32_t Secondary = 0; ///< Secondary rounds that must leave with the replaced gun.

        /// @param other Revalidated receipt for the same grant.
        /// @return Whether this transaction still has the same effect on the inventory.
        bool operator==(const Collection& other) const = default;
    };

    /// A participant's issued equipment. Pickup sharing never changes ownership checks.
    class MULTIPLAYER_API Stock
    {
    public:
        /// @param item Catalog entry with the maximum size of an ammunition box.
        /// @param equipped Server-selected weapon.
        /// @param fitted Mask of installed suppressors.
        /// @return Canonical amount to release, or no value when the item must stay equipped.
        std::optional<Item> Offer(Item item, unsigned equipped, std::uint32_t fitted) const noexcept;
        /// @param item Contents of the host's world pickup.
        /// @param equipped Server-selected weapon.
        /// @param slots Number of weapon slots in this mission.
        /// @param limit Native reserve capacity for an ammunition pickup.
        /// @return Exact gain, remainder and required weapon replacement.
        std::optional<Collection> Plan(Item item, unsigned equipped, std::size_t slots, unsigned limit) const noexcept;
        /// @param item Earned weapon, rounds or equipment.
        /// @return Whether the whole quantity fit without duplicating a unique item.
        bool Credit(Item item) noexcept;
        /// @param item Proposed expenditure. A zero weapon quantity queries ownership.
        /// @return Whether the requested quantity is actually held.
        bool Has(Item item) const noexcept;
        /// @param item Transfer to the world or a used supply. A weapon must include its exact magazine.
        /// @return Whether the entire debit succeeded.
        bool Spend(Item item) noexcept;
        /// @param weapon Definition of a weapon already held.
        /// @param reserve Independent secondary mode ammunition.
        void SetSecondary(unsigned weapon, std::uint32_t reserve) noexcept;
        /// @param weapon Definition of the weapon in use.
        /// @param alternate Whether to debit the independent secondary mode.
        /// @return Whether one shot was charged to the corresponding weapon.
        bool Fire(unsigned weapon, bool alternate = false) noexcept;
        /// @param weapon Held definition.
        /// @param pool Loose rounds used by this gun.
        /// @param capacity Maximum rounds in one magazine.
        /// @param quantity Maximum rounds inserted by this action.
        /// @return Number of rounds actually moved from the reserve.
        unsigned Load(unsigned weapon, unsigned pool, unsigned capacity, unsigned quantity) noexcept;
        /// @param pool Shared ammunition index from the weapon definition.
        /// @param minimum Minimum reserve granted by the title's infinite ammo rule.
        void Refill(unsigned pool, unsigned minimum) noexcept;
        /// @param pool Shared reserve index.
        /// @return Loose rounds, excluding all loaded magazines.
        unsigned Reserve(unsigned pool) const noexcept;
        /// @param weapon Weapon definition.
        /// @return Current magazine, or zero if the weapon is absent.
        unsigned Loaded(unsigned weapon) const noexcept;
        /// @param weapon Weapon definition.
        /// @return Independent launcher stock or zero.
        unsigned Secondary(unsigned weapon) const noexcept;
        /// @return How many weapon slots are occupied.
        unsigned Count() const noexcept;

        /// @return Stored kits.
        unsigned Packs() const noexcept
        {
            return packs;
        }

    private:
        /// Magazine contents travel with the gun and cannot fund a loose ammo transfer.
        struct Weapon
        {
            std::uint32_t Secondary = 0; ///< Independent alternate fire supply.
            std::uint16_t Rounds = 0;    ///< Magazine.
            bool Held = false;           ///< This definition occupies a slot.
        };

        std::array<Weapon, Inventory::WeaponCount> weapons = {};     ///< At most one instance per definition.
        std::array<bool, Inventory::WeaponCount> suppressors = {};   ///< Owned attachments.
        std::array<std::uint16_t, Inventory::AmmoCount> rounds = {}; ///< Loose ammunition and grenades.
        std::uint8_t packs = 0;                                      ///< Stored first aid.
    };
}
