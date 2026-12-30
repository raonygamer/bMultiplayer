#include <multiplayer/campaign/WorldItems.hpp>

#include <multiplayer/campaign/Treatment.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/fixes/PickupPool.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::campaign
{
    using foundry::fixes::PickupPool;

    using black::Pickup;
    using black::PickupManager;
    using black::World;
    using foundry::GPointer;

    namespace
    {
        /// @note USA 0x1EAD53 tests the pickup in EDI after the stock height and distance checks.
        constexpr foundry::game::CodeSite Contact = { { 0x001EAD53 }, "8B 87 40 01 00 00 83 F8 04 0F 87 ? ? ? ? FF 24 85" };
        /// @note The injured branch at 0x1EADDE precedes the sound and immediate use of a small pack.
        constexpr foundry::game::CodeSite FirstAid = { { 0x001EADF5 }, "8B 0D ? ? ? ? 8B 91 C8 D3 00 00 8B 72 30 6A 00 B8 05 00 00 00" };
        /// @note TakeHealthPack has saved ESI and accepted the pack. EDI still holds the contact until AL increments.
        constexpr foundry::game::CodeSite StoreKit = { { 0x001EA6D3 }, "FE C0 57 0F BE F8 88 81 E1 08 00 00" };
        /// @note Only the pickup iterator calls TakeHealthPack with the pickup in EDI.
        constexpr foundry::game::CodeSite KitReturn = { { 0x001EAE25 }, "84 C0 75 22 8B 8F 40 01 00 00" };
        /// @note The collision iterator continues with AL set when the item was not collected.
        constexpr foundry::game::CodeSite Skip = { { 0x001EAF1D }, "5F 5E B0 01 5B 8B E5 5D C3" };
    }

    WorldItems::WorldItems(API& service, Events& channel, const RoomSettings& options, Armory& supplies, Injuries& health, Actors& characters, Sightline& queries) noexcept :
        network(service),
        events(channel),
        settings(options),
        injuries(health),
        armory(supplies),
        actors(characters),
        sight(queries)
    {
    }

    bool WorldItems::Enabled() const noexcept
    {
        return ready && settings.Get().has_value() && network.GetRoom().Local < Capacity && *PickupManager::Current;
    }

    bool WorldItems::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Contact, FirstAid, StoreKit, KitReturn, Treatment::RefuseKit, Skip };
        if (!black::Inventory::BeginTake || !black::Inventory::Limits || !black::Inventory::AddAmmo || !PickupManager::DropWeapon ||
            !PickupManager::Remove || !PickupManager::Spawn || !PickupManager::Current ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "pickup collection", Sites))
            return false;
        hooks.HookInstruction(Contact.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            rounds = remainder = 0;
            if (!Enabled())
                return;
            const GPointer<Pickup> pickup(cpu.GetRegister(bjit::guest::Register::EDI));
            // The catalog selects immediate use or storage. Let BLACK test health
            // and pouch space before reserving either kind of pack on the host.
            if (pickup && pickup->Kind != static_cast<unsigned>(ItemKind::Kit) && !Touch(*pickup, false))
                cpu.ContinueAt(Skip.Address);
        });
        hooks.HookInstruction(FirstAid.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            const GPointer<Pickup> pickup(cpu.GetRegister(bjit::guest::Register::EDI));
            if (Enabled() && pickup && !Touch(*pickup, false))
                cpu.ContinueAt(Skip.Address);
        });
        hooks.HookInstruction(StoreKit.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            const GPointer<const bjit::guest::Address> stack(cpu.GetRegister(bjit::guest::Register::ESP));
            const GPointer<Pickup> pickup(cpu.GetRegister(bjit::guest::Register::EDI));
            if (Enabled() && stack[1] == KitReturn.Address && pickup && !Touch(*pickup, false))
                cpu.ContinueAt(Treatment::RefuseKit.Address);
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
                exchanging = full && nearest && network.GetRoom().Mode == Role::Guest;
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
            if (!Enabled() || manager != *PickupManager::Current)
                return original(manager, id, pose, impulse, spin, count);
            const auto& inventory = World::Get()->Local.Carried;
            const bool swap = inventory.State == black::Inventory::Activity::Taking && inventory.Weapon && inventory.Weapon->ID == id;
            const auto room = network.GetRoom();
            if (room.Mode == Role::Guest && synced)
            {
                // The server creates the replacement from its own equipped slot.
                // Suppress the local duplicate, including AI deaths.
                if (swap)
                    exchanging = false;
                return;
            }
            // AI loot is recorded by the next pool scan. Swaps need a donor lock
            // immediately, including the first placement on a new page.
            if (room.Mode != Role::Host || !swap)
                return original(manager, id, pose, impulse, spin, count);
            const auto slot = PickupPool::Prepare(*manager);
            original(manager, id, pose, impulse, spin, count);
            if (slot && PickupPool::Find(*manager, *slot))
                Track(*slot, room.Local);
        });
        return true;
    }

    bool WorldItems::Placed::Matches(const Pickup& pickup) const noexcept
    {
        return pickup.Active && !pickup.Removing && !pickup.Object.ID() && SpawnFrame == pickup.SpawnFrame &&
               pickup.Kind == static_cast<unsigned>(Item.Kind) && pickup.Variant == Item.Variant;
    }

    std::optional<Parcel> WorldItems::Identify(const Pickup& pickup) const
    {
        if (!pickup.Active || pickup.Removing || pickup.Kind == 3 || pickup.Kind > 4)
            return {};
        const auto index = PickupPool::Index(**PickupManager::Current, pickup);
        if (index && *index < ground.size() && ground[*index] && ground[*index]->Matches(pickup))
            return ground[*index]->Item;
        if (!pickup.Object.ID())
            return {};
        Parcel result{ pickup.Object.ID(), {}, pickup.Rounds, static_cast<ItemKind>(pickup.Kind), pickup.Variant, unit };
        std::copy_n(pickup.Position.begin(), 3, result.Point.begin());
        return result;
    }

    void WorldItems::Bind(std::size_t index, const Placed& placed)
    {
        // A replacement can arrive after the native object has retired but
        // before Update has noticed. Keep its new slot across that scan.
        const auto [entry, inserted] = drops.try_emplace(placed.Item.Key, index);
        if (!inserted && entry->second != index)
        {
            ground[entry->second].reset();
            entry->second = index;
        }
        ground[index] = placed;
    }

    void WorldItems::Unbind(std::size_t index)
    {
        if (ground[index])
        {
            drops.erase(ground[index]->Item.Key);
            ground[index].reset();
        }
    }

    std::optional<std::size_t> WorldItems::Locate(const Parcel& key) const
    {
        const auto& manager = **PickupManager::Current;
        if (key.Dropped)
        {
            const auto entry = drops.find(key.Key);
            if (entry == drops.end())
                return {};
            const auto index = entry->second;
            const auto* item = PickupPool::Find(manager, index);
            if (item && ground[index]->Item.Same(key) && ground[index]->Matches(*item))
                return index;
            return {};
        }
        for (std::size_t i = 0; i < ground.size(); ++i)
        {
            const auto* item = PickupPool::Find(manager, i);
            if (item && item->Active && !item->Removing && item->Kind == static_cast<unsigned>(key.Kind) &&
                item->Variant == key.Variant && item->Object.ID() == key.Key)
                return i;
        }
        return {};
    }

    bool WorldItems::Touch(Pickup& pickup, bool weapon)
    {
        const auto room = network.GetRoom();
        if (room.IsDedicatedServer() || (pickup.Kind == 3 && room.Mode == Role::Guest))
            return false;
        auto item = Identify(pickup);
        // Contact can happen on the spawn frame, before the pool scan.
        // Bind the real drop now and deny contacts with guest-created copies.
        if (!item && !pickup.Object.ID() && pickup.Kind != 3 && pickup.Kind <= 4)
        {
            if (room.Mode == Role::Host)
                if (const auto index = PickupPool::Index(**PickupManager::Current, pickup))
                {
                    Track(*index, Unassigned);
                    item = Identify(pickup);
                }
            if (!item)
                return false;
        }
        if (!item)
            return true;
        // A fall can start between a grant and the next contact in the same frame.
        if (World::Get()->Local.LifeState != black::Character::Alive)
            return false;
        auto& manager = **PickupManager::Current;
        if (item->Dropped)
        {
            const auto index = PickupPool::Index(manager, pickup);
            if (!index || *index >= ground.size() || !ground[*index] || ground[*index]->Reserved || (ground[*index]->ReleasedBy == network.GetParticipant(room.Local) && (ground[*index]->Donor || clock < ground[*index]->Locked)))
                return false;
        }
        if (item->Kind == ItemKind::Weapon && !weapon)
            return true;
        if (room.Mode == Role::Host)
        {
            item = Portion(*item, PickupShare::Host);
            if (!item)
                return false;
            if (!Shares(*item) && std::ranges::any_of(peers, [&](const Peer& peer)
            {
                return peer.Held && peer.Held->Item.Same(*item);
            }))
                return false;
        }
        else
        {
            if (!synced)
                return false;
            if (!selection && (!request || (weapon && request->Automatic())) && Supplies::CanTake(manager, World::Get()->Local, pickup))
            {
                // The ordered stream releases the previous reservation before
                // the weapon claim. A late grant carries the superseded ticket.
                if (request)
                    Finish(false);
                Begin(Exchange::Claim, *item);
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
        if (network.GetRoom().Mode == Role::Host)
        {
            if (auto* share = Shares(*item))
            {
                const auto remaining = item->Dropped && item->Kind == ItemKind::Ammo ? std::exchange(remainder, 0) : std::uint16_t{};
                if (!share->Consume(PickupShare::Host, remaining) || remaining)
                    return false;
                Retain(*item);
                return true;
            }
        }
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
                if (!left)
                    Remember(*item);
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
        {
            Remember(*item);
            Finish(true);
        }
        return true;
    }

    void WorldItems::Track(std::size_t index, std::uint8_t owner)
    {
        const auto& manager = **PickupManager::Current;
        const auto* current = PickupPool::Find(manager, index);
        if (!current)
            return;
        if (index >= ground.size())
            ground.resize(PickupPool::GetCapacity(manager));
        const auto& pickup = *current;
        if (!pickup.Active || pickup.Removing || pickup.Object.ID() || pickup.Kind == 3 || pickup.Kind > 4)
            return;
        Parcel item{ 0, {}, 1, static_cast<ItemKind>(pickup.Kind), pickup.Variant, unit, owner, true };
        if (item.Kind == ItemKind::Weapon)
            item.Amount = pickup.Rounds;
        else if (item.Kind == ItemKind::Ammo)
        {
            // Only weapons store their magazine on the pickup itself.
            const auto catalog = manager.Catalog;
            if (!catalog || !catalog->Ammunition || item.Variant >= catalog->Counts[1])
                return;
            item.Amount = catalog->Ammunition[item.Variant].Rounds;
        }
        item.Key = ++serial;
        std::copy_n(pickup.Position.begin(), 3, item.Point.begin());
        Displace(index);
        Bind(index, { item, pickup.SpawnFrame, owner == 0 ? clock + 1600 : 0, false });
        if (owner < Capacity)
            ground[index]->ReleasedBy = network.GetParticipant(owner);
        Publish(Exchange::Place, item);
    }

    bool WorldItems::Place(Parcel& item, bool reserved, const Player* owner)
    {
        if (const auto index = Supplies::Place(**PickupManager::Current, item, owner))
        {
            auto& manager = **PickupManager::Current;
            const auto* pickup = PickupPool::Find(manager, *index);
            if (!pickup)
                return false;
            if (*index >= ground.size())
                ground.resize(PickupPool::GetCapacity(manager));
            // A baseline can contain old drops from a previous occupant of this slot.
            const bool released = owner || (synced && item.Owner == network.GetRoom().Local);
            Displace(*index);
            Bind(*index, { item, pickup->SpawnFrame, released ? clock + 1600 : 0, reserved });
            if (released)
            {
                ground[*index]->ReleasedBy = network.GetParticipant(item.Owner);
                if (item.Kind != ItemKind::Weapon)
                {
                    const auto* actor = owner ? owner : network.GetSample(item.Owner);
                    if (actor)
                        ground[*index]->Donor = { actor->Feet[0], actor->Feet[2] };
                }
            }
            if (!owner && item.Basis != PackedBasis{})
                Move(item);
            return true;
        }
        return false;
    }

    void WorldItems::Erase(std::size_t index)
    {
        const auto manager = *PickupManager::Current;
        const auto pickup = GPointer<Pickup>::Of(PickupPool::Find(*manager, index));
        if (!pickup)
        {
            Unbind(index);
            return;
        }
        if (manager->Nearest == pickup)
            manager->Nearest = nullptr;
        removing = true;
        PickupManager::Remove(manager, pickup, 0);
        removing = false;
        Unbind(index);
    }

    void WorldItems::Remove(const Parcel& item)
    {
        if (const auto index = Locate(item))
            Erase(*index);
        if (item.Dropped)
            std::erase_if(waiting, [&](const Placed& held)
            {
                return held.Item.Same(item);
            });
    }

    void WorldItems::Remember(const Parcel& item)
    {
        if (item.Dropped)
        {
            // A host removal may race a native eviction, before the next scan.
            // Forget the binding without removing the new object in that slot.
            if (const auto entry = drops.find(item.Key); entry != drops.end() && ground[entry->second]->Item.Same(item))
                Unbind(entry->second);
            return;
        }
        if (taken.size() < 2048 && !std::ranges::any_of(taken, [&](const Parcel& prior)
        {
            return item.Same(prior);
        }))
            taken.push_back(item);
    }
}
