#include <multiplayer/campaign/WorldItems.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::campaign
{
    using black::Pickup;
    using black::PickupManager;
    using black::World;
    using foundry::GPointer;

    namespace
    {
        /// @note USA 0x1EAD53 tests the pickup in EDI after the stock height and distance checks.
        constexpr foundry::game::CodeSite Contact = { { 0x001EAD53 }, "8B 87 40 01 00 00 83 F8 04 0F 87 ? ? ? ? FF 24 85" };
        /// @note The collision iterator continues with AL set when the item was not collected.
        constexpr foundry::game::CodeSite Skip = { { 0x001EAF1D }, "5F 5E B0 01 5B 8B E5 5D C3" };

        /// @param manager Loaded pickup pool.
        /// @param pickup Object candidate.
        /// @return A pool slot only for pointers inside the manager's own array.
        std::optional<std::size_t> Slot(const PickupManager& manager, const Pickup& pickup)
        {
            for (std::size_t i = 0; i < manager.Items.size(); ++i)
                if (&manager.Items[i] == &pickup && manager.Occupied[i])
                    return i;
            return {};
        }
    }

    WorldItems::WorldItems(API& service, Events& channel, const RoomSettings& options) noexcept :
        network(service),
        events(channel),
        settings(options)
    {
    }

    bool WorldItems::Enabled() const noexcept
    {
        return ready && settings.Get().has_value() && network.GetRoom().Local < Capacity && *PickupManager::Current;
    }

    bool WorldItems::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array sites = { Contact, Skip };
        if (!black::Inventory::BeginTake || !black::Inventory::Limits || !black::Inventory::AddAmmo || !PickupManager::DropWeapon ||
            !PickupManager::Remove || !PickupManager::Spawn || !PickupManager::Current ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "pickup collection", sites))
            return false;
        hooks.HookInstruction(Contact.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            rounds = remainder = 0;
            if (!Enabled())
                return;
            const GPointer<Pickup> pickup(cpu.GetRegister(bjit::guest::Register::EDI));
            if (pickup && !Touch(*pickup, false))
                cpu.ContinueAt(Skip.Address);
        });
        hooks.HookFunction(black::Inventory::BeginTake, [this](auto& original, GPointer<black::Inventory> inventory, std::uint32_t replace)
        {
            // The per-frame call with zero only tests availability. Interact passes one,
            // both when filling a slot and when replacing the current gun.
            const bool local = replace && Enabled() && inventory.Get() == &World::Get()->Local.Carried;
            if (!local)
                return original(inventory, replace);
            const auto nearest = (*PickupManager::Current)->Nearest;
            if (nearest && !granting && !Touch(*nearest, true))
                return false;
            const bool full = std::ranges::all_of(inventory->GetSlots(), [](auto slot)
            {
                return !!slot;
            });
            const bool takenWeapon = original(inventory, replace);
            if (takenWeapon)
                exchanging = full && nearest && settings.Get()->IsExclusive(nearest->Kind);
            return takenWeapon;
        });
        hooks.HookFunction(black::Inventory::AddAmmo, [this](auto& original, GPointer<black::Inventory> inventory, std::uint32_t pool, std::uint32_t amount)
        {
            if (!rounds || !Enabled() || inventory.Get() != &World::Get()->Local.Carried || pool >= inventory->Ammo.size())
                return original(inventory, pool, amount);
            const auto box = std::exchange(rounds, 0);
            const auto before = inventory->Ammo[pool];
            original(inventory, pool, static_cast<std::uint32_t>(box));
            const auto received = std::clamp<int>(inventory->Ammo[pool] - before, 0, box);
            remainder = static_cast<std::uint16_t>(box - received);
        });
        hooks.HookFunction(PickupManager::Remove, [this](auto& original, GPointer<PickupManager> manager, GPointer<Pickup> pickup, std::uint32_t notify)
        {
            if (notify && !removing && Enabled() && manager == *PickupManager::Current && pickup && pickup->Active && !pickup->Removing && !Collected(*pickup))
                return;
            original(manager, pickup, notify);
        });
        hooks.HookFunction(PickupManager::DropWeapon, [this](auto& original, GPointer<PickupManager> manager, std::uint32_t id, GPointer<black::CameraMatrix> pose, GPointer<void> impulse, GPointer<void> spin, std::uint32_t count)
        {
            if (!Enabled() || manager != *PickupManager::Current || !settings.Get()->IsExclusive(static_cast<unsigned>(ItemKind::Weapon)))
                return original(manager, id, pose, impulse, spin, count);
            const auto& inventory = World::Get()->Local.Carried;
            const bool swap = inventory.State == black::Inventory::Activity::Taking && inventory.Weapon && inventory.Weapon->ID == id;
            const auto room = network.GetRoom();
            if (room.Mode == Role::Guest && synced)
            {
                // An AI death is mirrored from the host. Only the guest's own completed swap can add a gun.
                if (swap && exchanging)
                {
                    exchanging = false;
                    const Item item{ ItemKind::Weapon, static_cast<std::uint8_t>(id), static_cast<std::uint16_t>(count) };
                    const auto variant = item.Variant(*manager);
                    if (variant >= 0)
                        Send(0, { Exchange::Swap, ++sequence, { 0, {}, item.Amount, item.Kind, static_cast<std::uint8_t>(variant), unit, room.Local, true } });
                    return;
                }
                if (!swap)
                    return;
            }
            const auto before = manager->Occupied;
            original(manager, id, pose, impulse, spin, count);
            if (room.Mode == Role::Host)
                for (std::size_t i = 0; i < before.size(); ++i)
                    if (!before[i] && manager->Occupied[i])
                        Track(i, swap ? room.Local : Unassigned);
        });
        return true;
    }

    std::optional<Parcel> WorldItems::Identify(const Pickup& pickup) const
    {
        if (!pickup.Active || pickup.Removing || pickup.Kind == 3 || pickup.Kind > 4)
            return {};
        const auto index = Slot(**PickupManager::Current, pickup);
        if (index && ground[*index])
        {
            const auto& item = ground[*index]->Item;
            if (static_cast<unsigned>(item.Kind) == pickup.Kind && item.Variant == pickup.Variant)
                return item;
        }
        if (!settings.Get()->IsExclusive(pickup.Kind) || !pickup.Object.ID())
            return {};
        Parcel result{ pickup.Object.ID(), {}, pickup.Rounds, static_cast<ItemKind>(pickup.Kind), pickup.Variant, unit };
        std::copy_n(pickup.Position.begin(), 3, result.Point.begin());
        return result;
    }

    std::optional<std::size_t> WorldItems::Locate(const Parcel& key) const
    {
        const auto& manager = **PickupManager::Current;
        for (std::size_t i = 0; i < ground.size(); ++i)
        {
            const auto& item = manager.Items[i];
            if (!manager.Occupied[i] || !item.Active || item.Removing || item.Kind != static_cast<unsigned>(key.Kind) || item.Variant != key.Variant)
                continue;
            if (key.Dropped ? ground[i] && ground[i]->Item.Same(key) : !ground[i] && item.Object.ID() == key.Key)
                return i;
        }
        return {};
    }

    bool WorldItems::Touch(Pickup& pickup, bool weapon)
    {
        const auto item = Identify(pickup);
        if (!item)
            return true;
        auto& manager = **PickupManager::Current;
        const auto room = network.GetRoom();
        if (item->Dropped)
        {
            const auto index = Slot(manager, pickup);
            if (!index || ground[*index]->Reserved || ground[*index]->Donor || clock < ground[*index]->Locked)
                return false;
        }
        if (item->Kind == ItemKind::Weapon && !weapon)
            return true;
        if (room.Mode == Role::Host)
        {
            if (std::ranges::any_of(peers, [&](const Peer& peer)
            {
                return peer.Held && peer.Held->Item.Same(*item);
            }))
                return false;
        }
        else
        {
            if (!synced)
                return false;
            if (!request && !selection && Supplies::CanTake(manager, World::Get()->Local, pickup))
            {
                request = Transfer{ Exchange::Claim, ++sequence, *item };
                // A retained weapon can be collected beyond its original doorway.
                request->Item.Unit = unit;
                Send(0, *request);
            }
            if (!request || request->Action != Exchange::Grant || !request->Item.Same(*item))
                return false;
        }
        if (item->Kind == ItemKind::Ammo && item->Dropped)
        {
            if (!Supplies::CanTake(manager, World::Get()->Local, pickup))
                return false;
            rounds = item->Amount;
        }
        return true;
    }

    bool WorldItems::Collected(Pickup& pickup)
    {
        const auto item = Identify(pickup);
        if (!item)
            return true;
        if (item->Dropped && item->Kind == ItemKind::Ammo)
        {
            const auto left = std::exchange(remainder, 0);
            const auto index = Locate(*item);
            if (index && left)
            {
                ground[*index]->Item.Amount = left;
                if (network.GetRoom().Mode == Role::Host)
                    Publish(Exchange::Place, ground[*index]->Item);
            }
            if (request && request->Action == Exchange::Grant && request->Item.Same(*item))
            {
                request->Item.Amount = left;
                Finish(true);
                return !left;
            }
            if (left)
                return false;
        }
        if (network.GetRoom().Mode == Role::Host)
        {
            Remember(*item);
            Publish(Exchange::Remove, *item);
        }
        else if (request && request->Action == Exchange::Grant && request->Item.Same(*item))
            Finish(true);
        return true;
    }

    void WorldItems::Track(std::size_t index, std::uint8_t owner)
    {
        const auto& pickup = (*PickupManager::Current)->Items[index];
        if (!pickup.Active || pickup.Removing || pickup.Kind != static_cast<unsigned>(ItemKind::Weapon))
            return;
        Parcel item{ ++serial, {}, pickup.Rounds, ItemKind::Weapon, pickup.Variant, unit, owner, true };
        std::copy_n(pickup.Position.begin(), 3, item.Point.begin());
        ground[index] = Placed{ item, owner == 0 ? clock + 1600 : 0, false };
        Publish(Exchange::Place, item);
    }

    bool WorldItems::Place(Parcel& item, bool reserved, const Player* owner)
    {
        if (const auto index = Supplies::Place(**PickupManager::Current, item, owner))
        {
            // A baseline can contain old drops from a previous occupant of this slot.
            const bool released = (owner || synced) && item.Owner == network.GetRoom().Local;
            ground[*index] = Placed{ item, released ? clock + 1600 : 0, reserved };
            if (released && item.Kind != ItemKind::Weapon)
            {
                const auto& feet = World::Get()->Local.Position;
                ground[*index]->Donor = { feet[0], feet[2] };
            }
            if (!owner && item.Basis != PackedBasis{})
                Move(item);
            return true;
        }
        return false;
    }

    void WorldItems::Remove(const Parcel& item)
    {
        if (const auto index = Locate(item))
        {
            const auto manager = *PickupManager::Current;
            const auto pickup = GPointer<Pickup>::Of(&manager->Items[*index]);
            if (manager->Nearest == pickup)
                manager->Nearest = nullptr;
            removing = true;
            PickupManager::Remove(manager, pickup, 0);
            removing = false;
            ground[*index].reset();
        }
        if (item.Dropped)
            std::erase_if(waiting, [&](const Parcel& held)
            {
                return held.Same(item);
            });
    }

    void WorldItems::Remember(const Parcel& item)
    {
        if (item.Dropped)
        {
            if (const auto index = Locate(item))
                ground[*index].reset();
            return;
        }
        if (taken.size() < 2048 && !std::ranges::any_of(taken, [&](const Parcel& prior)
        {
            return item.Same(prior);
        }))
            taken.push_back(item);
    }
}
