#include <multiplayer/campaign/Inventory.hpp>
#include <multiplayer/campaign/Supplies.hpp>

#include <foundry/black/Character.hpp>
#include <foundry/black/PickupManager.hpp>
#include <foundry/black/Weapon.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    std::string_view Item::Name() const noexcept
    {
        constexpr std::array<std::string_view, Inventory::WeaponCount> Guns = {
            "DC3 ELITE", "SPAS-12", "WA2000", "UZI", "G36C", "AK-47", "RPG", "M203",
            "MAC-10 ELITE", "P90", "M249", ".357 MAGNUM", "M16", "REMINGTON 870", "GLOCK 19", "MP5", "M16A2"
        };
        constexpr std::array<std::string_view, Inventory::AmmoCount> Pools = {
            "PISTOL AMMO", "SHOTGUN SHELLS", "SMG AMMO", "RIFLE AMMO", "ROCKETS", "40 MM GRENADES",
            "SNIPER AMMO", "FRAG GRENADES", "M249 AMMO", "MAGNUM AMMO"
        };
        if (Kind == ItemKind::Kit)
            return "FIRST AID KIT";
        if (Kind == ItemKind::Ammo)
            return ID < Pools.size() ? Pools[ID] : "AMMUNITION";
        return ID < Guns.size() ? Guns[ID] : "WEAPON";
    }

    int Item::Variant(const black::PickupManager& manager) const noexcept
    {
        const auto table = manager.Catalog;
        if (!table)
            return -1;
        if (Kind == ItemKind::Kit)
            return table->Counts[2] ? 0 : -1;
        if (Kind == ItemKind::Ammo)
        {
            if (table->Ammunition)
                for (unsigned i = 0; i < table->Counts[1]; ++i)
                    if (table->Ammunition[i].Pool == ID)
                        return static_cast<int>(i);
            return -1;
        }
        if (Kind == ItemKind::Suppressor)
        {
            const auto* database = black::WeaponDatabase::Current ? black::WeaponDatabase::Get() : nullptr;
            const auto* weapon = database ? database->Definition(ID) : nullptr;
            if (weapon && table->Attachments)
                for (unsigned i = 0; i < table->Counts[4]; ++i)
                    if (table->Attachments[i].Item == weapon->Name)
                        return static_cast<int>(i);
            return -1;
        }
        if (table->Equipment)
            for (unsigned i = 0; i < table->Counts.front(); ++i)
                if (table->Equipment[i].Weapon == ID)
                    return static_cast<int>(i);
        return -1;
    }

    std::size_t Inventory::Follow(const Inventory& previous, std::size_t selection) const noexcept
    {
        if (!Count || selection >= previous.Count)
            return 0;
        const auto& before = previous.Items[selection].Held;
        for (std::size_t i = 0; i < Count; ++i)
        {
            const auto& item = Items[i].Held;
            if (item.Kind == before.Kind && item.ID == before.ID)
                return i;
        }
        return std::min(selection, Count - 1);
    }

    Inventory Inventory::Read(const black::Character& player) noexcept
    {
        Inventory result;
        const auto& inventory = player.Carried;
        const auto primary = inventory.Weapon;
        const auto append = [&](Item item) -> InventoryEntry&
        {
            auto& entry = result.Items[result.Count++];
            entry.Held = item;
            if (const auto selected = Supplies::Select(player, item))
                entry.Offer = selected->Amount;
            return entry;
        };
        std::array<bool, WeaponCount> fitted{};
        const auto add = [&](auto weapon, bool equipped)
        {
            if (!weapon || weapon->ID >= WeaponCount || !weapon->Primary || result.Count >= WeaponCount)
                return;
            auto& entry = append({ ItemKind::Weapon, weapon->ID, weapon->Primary->Rounds, equipped });
            entry.Suppressed = fitted[weapon->ID] = weapon->Suppressed;
            const auto optics = weapon->Optics;
            if (!optics)
                return;
            entry.Magazine = optics->MagazineSize;
            if (optics->AmmoKind < inventory.Ammo.size())
                entry.Reserve = inventory.Ammo[optics->AmmoKind];
        };
        add(primary, true);
        for (const auto weapon : inventory.GetSlots())
            if (weapon != primary)
                add(weapon, false);
        if (player.HealthPacks)
            append({ ItemKind::Kit, 0, player.HealthPacks });
        for (std::uint8_t i = 0; i < inventory.Ammo.size(); ++i)
            if (inventory.Ammo[i])
                append({ ItemKind::Ammo, i, inventory.Ammo[i] });
        if (inventory.Suppressors)
            for (std::uint8_t i = 0; i < inventory.SuppressorCount && i < WeaponCount; ++i)
                if (inventory.Suppressors[i])
                    append({ ItemKind::Suppressor, i, 1, fitted[i] });
        return result;
    }
}
