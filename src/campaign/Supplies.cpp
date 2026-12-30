#include <multiplayer/campaign/Supplies.hpp>

#include <multiplayer/InventoryEvents.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/black/Collision.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/debug/MissionTools.hpp>
#include <foundry/fixes/PickupPool.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using foundry::fixes::PickupPool;

    using foundry::GPointer;

    namespace
    {
        /// @param body Character whose weapon would leave the pool.
        /// @param id Definition ID.
        /// @return The active slot index, including slots exposed by other mods.
        std::optional<std::size_t> Locate(const black::Character& body, unsigned id)
        {
            const auto slots = body.Carried.GetSlots();
            for (std::size_t i = 0; i < slots.size(); ++i)
                if (slots[i] && slots[i]->ID == id)
                    return i;
            return {};
        }

        /// @param weapon A carried, unequipped weapon.
        /// @return Index in the engine's occupied instance pool.
        std::optional<std::size_t> Index(GPointer<black::WeaponInstance> weapon)
        {
            auto* db = black::WeaponDatabase::Current ? black::WeaponDatabase::Get() : nullptr;
            if (!db || !db->Instances || !db->Occupied || !weapon || !black::WeaponInstance::Release)
                return {};
            const auto offset = weapon.GetAddress() - db->Instances.GetAddress();
            // The release loop in BLACK indexes this table with a sign-extended byte.
            if (offset % sizeof(black::WeaponInstance) || offset / sizeof(black::WeaponInstance) >= 128)
                return {};
            const auto index = offset / sizeof(black::WeaponInstance);
            if (!db->Occupied[index])
                return {};
            return index;
        }
    }

    std::optional<Item> Supplies::Select(const black::Character& body, Item item) noexcept
    {
        const auto manager = black::PickupManager::Current ? *black::PickupManager::Current : nullptr;
        if (!manager || !manager->Catalog)
            return {};
        const int variant = item.Variant(*manager);
        if (variant < 0)
            return {};
        auto& carried = body.Carried;
        switch (item.Kind)
        {
        case ItemKind::Kit:
            if (!body.HealthPacks)
                return {};
            item.Amount = 1;
            break;
        case ItemKind::Ammo:
            if (!manager->Catalog->Ammunition || item.ID >= carried.Ammo.size() || !carried.Ammo[item.ID])
                return {};
            item.Amount = std::min(carried.Ammo[item.ID], manager->Catalog->Ammunition[variant].Rounds);
            if (item.ID == 7)
                item.Amount = 1;
            break;
        case ItemKind::Suppressor:
            if (!carried.Suppressors || item.ID >= carried.SuppressorCount || !carried.Suppressors[item.ID])
                return {};
            if (const auto index = Locate(body, item.ID); index && carried.GetSlots()[*index]->Suppressed)
                return {};
            item.Amount = 1;
            break;
        case ItemKind::Weapon: {
            const auto index = Locate(body, item.ID);
            const auto slots = carried.GetSlots();
            if (!index || carried.Busy || carried.State != black::Inventory::Activity::None || !slots[*index]->Primary ||
                !Index(slots[*index]) || !carried.Weapon || std::ranges::count_if(slots, [](auto slot)
            {
                return !!slot;
            }) < 2)
                return {};
            item.Amount = slots[*index]->Primary->Rounds;
            item.Equipped = slots[*index] == carried.Weapon;
            break;
        }
        }
        return item;
    }

    bool Supplies::Give(black::Character& player, Item item)
    {
        auto& held = player.Carried;
        if (item.Kind == ItemKind::Ammo)
        {
            if (item.ID >= held.Ammo.size() || !item.Amount || held.Ammo[item.ID] < item.Amount)
                return false;
            held.Ammo[item.ID] -= item.Amount;
            return true;
        }
        const auto current = Select(player, item);
        if (!current || current->Amount != item.Amount)
            return false;
        if (item.Kind == ItemKind::Kit)
            --player.HealthPacks;
        else if (item.Kind == ItemKind::Suppressor)
            held.Suppressors[item.ID] = 0;
        else
        {
            const auto slot = Locate(player, item.ID);
            if (!slot || current->Equipped)
                return false;
            auto& weapon = held.GetSlots()[*slot];
            const auto index = Index(weapon);
            if (!index || (held.Next == weapon && held.Next != held.Weapon))
                return false;
            // Same order as the retail full-inventory swap at 0x1E2A83.
            black::WeaponInstance::Release(weapon);
            black::WeaponDatabase::Get()->Occupied[*index] = 0;
            weapon = nullptr;
            WeaponRemoved event(held, *slot);
            foundry::GetRuntime().GetEvents().Publish(event);
        }
        return true;
    }

    namespace
    {
        /// @param world Loaded world used for collision queries.
        /// @param player Authoritative view of the player dropping the item.
        /// @param placement Initial release point, or reachable ground for a fixed placement.
        /// @return Whether BLACK created a native dynamic pickup.
        bool Launch(black::World& world, const Player& player, foundry::debug::LevelPickup& placement)
        {
            using namespace black;

            struct Trace
            {
                WorldHit Hit;  ///< Result returned by the world collision query.
                Vector4 Start; ///< First point on the ray.
                Vector4 End;   ///< Last point on the ray.
            };

            auto& point = placement.Position;
            point = player.Feet;
            point[1] += .12f;
            if (!WorldHit::Trace)
                return false;
            const auto allocation = foundry::GAllocator::Allocate(sizeof(Trace) + 15);
            if (!allocation)
                return false;
            const GPointer<Trace> ray((allocation.GetAddress() + 15) & ~15u);
            *ray = {};
            const auto trace = [&]
            {
                return WorldHit::Trace(GPointer<Vector4>::Of(&ray->Start), GPointer<Vector4>::Of(&ray->End), GPointer<World>::Of(&world), WorldHit::Ground, 0, 0, GPointer<WorldHit>::Of(&ray->Hit));
            };
            const auto drop = Release::From(player, static_cast<ItemKind>(placement.Kind));
            const auto& forward = drop.Forward;
            // Check beyond the release point to leave room for the model.
            ray->Start = { point[0], drop.Origin[1], point[2], 0 };
            ray->End = { point[0] + .68f * forward[0], drop.Origin[1], point[2] + .68f * forward[2], 0 };
            if (Pickup::Refresh && !trace())
            {
                const foundry::debug::LevelPickup released{ placement.Kind, placement.Variant, drop.Origin };
                if (foundry::GetRuntime().GetMissionTools().GetLevels().Drop(released, { drop.Linear, drop.Angular, std::atan2(forward[0], forward[2]), placement.Kind == static_cast<unsigned>(ItemKind::Weapon) ? .45f : 0.f }))
                {
                    foundry::GAllocator::Free(allocation);
                    point = drop.Origin;
                    return true;
                }
            }
            for (float distance : { 1.4f, .85f, .4f })
            {
                ray->Start = { point[0], point[1] + .55f, point[2], 0 };
                ray->End = { point[0] + forward[0] * distance, ray->Start[1], point[2] + forward[2] * distance, 0 };
                if (trace())
                    continue;
                ray->Start = ray->End;
                ray->End[1] -= 1.7f;
                if (trace() && ray->Hit.Normal[1] >= .55f)
                {
                    point = { ray->Hit.Point[0], ray->Hit.Point[1] + .12f, ray->Hit.Point[2] };
                    break;
                }
            }
            foundry::GAllocator::Free(allocation);
            return false;
        }
    }

    bool Supplies::Valid(const black::PickupManager& manager, const Parcel& parcel) noexcept
    {
        const auto table = manager.Catalog;
        const auto index = parcel.Variant;
        if (!table || !manager.Models)
            return false;
        switch (parcel.Kind)
        {
        case ItemKind::Kit:
            return index < table->Counts[2] && (!index || parcel.Owner == Unassigned) && parcel.Amount == 1;
        case ItemKind::Suppressor:
            return index < table->Counts[4] && table->Attachments && parcel.Amount == 1;
        case ItemKind::Ammo:
            return index < table->Counts[1] && table->Ammunition && table->Ammunition[index].Pool < Inventory::AmmoCount && parcel.Amount && parcel.Amount <= table->Ammunition[index].Rounds;
        case ItemKind::Weapon: {
            const auto* db = black::WeaponDatabase::Current ? black::WeaponDatabase::Get() : nullptr;
            if (!db || !table->Equipment || index >= table->Counts[0])
                return false;
            const auto* weapon = db->Definition(table->Equipment[index].Weapon);
            return weapon && weapon->Optics && weapon->Name == table->Equipment[index].Item && parcel.Amount <= weapon->Optics->MagazineSize;
        }
        }
        return false;
    }

    Supplies::Space Supplies::Availability(black::PickupManager& manager)
    {
        if (PickupPool::Prepare(manager))
            return Space::Ready;
        // With no extension available, prefer waiting for a pending collection to finish.
        for (const auto& item : manager.Items)
            if (item.Removing)
                return Space::Retiring;
        return Space::Full;
    }

    std::optional<std::size_t> Supplies::Place(black::PickupManager& manager, Parcel& parcel, const Player* owner)
    {
        if (!Valid(manager, parcel))
            return {};
        const auto slot = PickupPool::Prepare(manager);
        if (!slot)
            return {};
        foundry::debug::LevelPickup placement{ static_cast<unsigned>(parcel.Kind), parcel.Variant, parcel.Point };
        if ((!owner || !Launch(*black::World::Get(), *owner, placement)) && !foundry::GetRuntime().GetMissionTools().GetLevels().Spawn(placement))
            return {};
        auto* pickup = PickupPool::Find(manager, *slot);
        if (!pickup || pickup->Kind != placement.Kind || pickup->Variant != placement.Variant)
            return {};
        parcel.Point = placement.Position;
        if (parcel.Kind == ItemKind::Weapon)
            pickup->Rounds = parcel.Amount;
        return slot;
    }

    bool Supplies::CanTake(const black::PickupManager& manager, const black::Character& body, const black::Pickup& pickup) noexcept
    {
        const auto table = manager.Catalog;
        const auto index = pickup.Variant;
        const auto& carried = body.Carried;
        if (!table || !pickup.Active || pickup.Removing || body.LifeState != black::Character::Alive)
            return false;
        switch (static_cast<ItemKind>(pickup.Kind))
        {
        case ItemKind::Kit:
            // Contact reaches us only after the native health or pouch test.
            return index < table->Counts[2];
        case ItemKind::Ammo: {
            if (index >= table->Counts[1] || !table->Ammunition)
                return false;
            const auto pool = table->Ammunition[index].Pool;
            return pool < carried.Ammo.size() && black::Inventory::Limits && carried.Ammo[pool] < black::Inventory::Limits.Get()[pool];
        }
        case ItemKind::Suppressor:
            return index < table->Counts[4] && table->Attachments;
        case ItemKind::Weapon: {
            if (index >= table->Counts[0] || !table->Equipment || carried.Busy || !carried.Weapon || carried.State != black::Inventory::Activity::None)
                return false;
            const auto id = table->Equipment[index].Weapon;
            return id < Inventory::WeaponCount && !Locate(body, id);
        }
        }
        return false;
    }
}
