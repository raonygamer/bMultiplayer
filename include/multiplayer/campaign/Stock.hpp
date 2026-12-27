#pragma once

#include <multiplayer/Rules.hpp>
#include <multiplayer/campaign/Inventory.hpp>

#include <array>

namespace multiplayer::campaign
{
    /// Upper bounds on what one guest can still transfer from the server's mission supply.
    /// Reloading only moves rounds between magazines and the shared reserve.
    class MULTIPLAYER_API Stock
    {
    public:
        static constexpr unsigned NoPool = Inventory::AmmoCount; ///< Item has no magazine.

        /// @param item Starting equipment or actual quantity collected.
        /// @param pool Pool shared by this weapon and its loose rounds.
        void Credit(Item item, unsigned pool = NoPool) noexcept;
        /// @param item Proposed deposit or expenditure.
        /// @param pool Pool associated with a weapon.
        /// @param rules Active host policy.
        /// @return Whether the item exists in sufficient quantity.
        bool Has(Item item, unsigned pool, const ServerRules& rules) const noexcept;
        /// @param item Deposit whose world slot or expenditure is confirmed.
        /// @param pool Pool associated with a weapon.
        /// @param rules Active host policy.
        /// @return Whether the entire debit succeeded.
        bool Spend(Item item, unsigned pool, const ServerRules& rules) noexcept;
        /// @param weapon Definition of a weapon already held.
        /// @param reserve Independent secondary mode ammunition.
        void SetSecondary(unsigned weapon, std::uint32_t reserve) noexcept;
        /// @param weapon Definition of the weapon in use.
        /// @return Whether one launch was charged to its secondary mode.
        bool FireSecondary(unsigned weapon) noexcept;
        /// @param pool Shared ammunition index from the weapon definition.
        /// @param minimum Minimum reserve granted by the title's infinite ammo rule.
        void Refill(unsigned pool, unsigned minimum) noexcept;
        /// @param rules Host settings since the last mission reset.
        /// @note A category available locally has an unknown balance for the rest of this attempt.
        void Observe(const ServerRules& rules) noexcept;

    private:
        std::array<bool, Inventory::WeaponCount> weapons = {};            ///< Unique definitions currently held.
        std::array<bool, Inventory::WeaponCount> suppressors = {};        ///< Owned attachments.
        std::array<unsigned, Inventory::AmmoCount> rounds = {};           ///< Loose rounds plus loaded magazines.
        std::array<std::uint32_t, Inventory::WeaponCount> secondary = {}; ///< Secondary modes consume their own reserves.
        unsigned packs = 0;                                               ///< Stored first aid only.
        std::uint8_t exclusive = ServerRules::All;                        ///< Categories continuously under server control.
    };
}
