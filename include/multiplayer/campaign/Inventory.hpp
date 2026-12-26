#pragma once

#include <multiplayer/Export.hpp>

#include <array>
#include <cstdint>
#include <string_view>

namespace black
{
    struct Character;
    struct PickupManager;
}

namespace multiplayer::campaign
{
    /// Native PickupManager::Spawn categories, excluding mission documents.
    enum class ItemKind : std::uint8_t
    {
        Kit = 0,       ///< Carried health kit.
        Ammo = 1,      ///< Reserve pool, including hand grenades.
        Weapon = 2,    ///< A weapon and the rounds in its magazine.
        Suppressor = 4 ///< An attachment for one weapon.
    };

    /// Stable identity and quantity, without pointers into a streaming unit.
    struct MULTIPLAYER_API Item
    {
        ItemKind Kind = ItemKind::Kit; ///< Kind given to the pickup manager.
        std::uint8_t ID = 0;           ///< Ammo pool or weapon definition ID.
        std::uint16_t Amount = 0;      ///< Rounds, grenades or packs.
        bool Equipped = false;         ///< Currently drawn or fitted.

        /// @param item Other inventory entry.
        /// @return Whether the display is unchanged.
        bool operator==(const Item& item) const = default;

        /// @return Short in-game name.
        std::string_view Name() const noexcept;

        /// @param manager Resident pickup catalog.
        /// @return Variant in this mission or -1 if unsupported.
        int Variant(const black::PickupManager& manager) const noexcept;
    };

    /// Snapshot taken only while the backpack is visible or a drop is requested.
    struct MULTIPLAYER_API Inventory
    {
        static constexpr unsigned WeaponCount = 17;                             ///< Standard weapon definitions.
        static constexpr unsigned AmmoCount = 10;                               ///< Reserve pools including grenades.
        std::array<Item, WeaponCount + AmmoCount + 1 + WeaponCount> Items = {}; ///< Weapons, packs, ammo and suppressors.
        std::size_t Count = 0;                                                  ///< Occupied entries in presentation order.

        /// @param player Current live player.
        /// @return Equipment and supplies held by this player.
        static Inventory Read(const black::Character& player) noexcept;

        /// @param other Next inventory.
        /// @return Whether the displayed selection and amounts remain valid.
        bool operator==(const Inventory& other) const = default;
    };
}
