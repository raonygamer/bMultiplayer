#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/WeaponLibrary.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/PickupManager.hpp>
#include <foundry/black/Weapon.hpp>

#include <cmath>

namespace multiplayer::campaign
{
    Armory::Armory(const RoomSettings& options, const WeaponLibrary& actions) noexcept :
        library(actions),
        settings(options)
    {
    }

    void Armory::Update(const API& network, const Player& local) noexcept
    {
        running = false;
        const auto owner = network.GetRoom().Mode == Role::Host ? network.GetParticipant(0) : 0;
        if (owner != host || issued != spawn)
        {
            if (owner != host || !retry)
                savedOwners = {};
            applied = {};
            owners = {};
            clocks = {};
            time = 0;
            reloads = {};
            host = owner;
            issued = spawn;
        }
        if (!owner || !spawn || !local.Ready || !local.InMission || !settings.Get())
            return;
        const auto* world = black::World::Get();
        if (!world || !(world->Timer.Time >= 0 && world->Timer.Time < 1.e8f))
            return;
        const auto now = static_cast<std::uint64_t>(std::round(static_cast<double>(world->Timer.Time) * 1000.));
        if (now < time)
        {
            clocks = {};
            reloads = {};
        }
        time = now;
        running = local.Playing;
        for (std::uint8_t i = 1; i < Capacity; ++i)
        {
            const auto peer = network.GetParticipant(i);
            if (peer != owners[i])
            {
                owners[i] = peer;
                if (peer != savedOwners[i])
                    savedOwners[i] = 0;
                held[i] = peer && retry && savedOwners[i] == peer ? saved[i] : starting;
                reloads[i] = {};
                clocks[i] = {};
            }
            if (peer)
            {
                if (const auto* player = network.GetPlayer(i); player && player->Playing && player->Weapon && player->Weapon - 1u == held[i].Equipped)
                {
                    const auto bit = 1u << held[i].Equipped;
                    if (player->Stance & Player::Suppressed)
                        held[i].Fitted |= bit;
                    else
                        held[i].Fitted &= ~bit;
                }
            }
            if (!peer || !reloads[i].Active())
                continue;
            const auto* state = network.GetPlayer(i);
            if (state && state->Down)
                reloads[i] = {};
            else if (running)
                reloads[i].Step(held[i].Items, time);
        }
    }

    const Stock* Armory::Balance(std::uint8_t slot) const noexcept
    {
        return slot < Capacity && owners[slot] ? &held[slot].Items : nullptr;
    }

    bool Armory::Select(std::uint8_t slot, std::uint8_t weapon) noexcept
    {
        if (!Deposit(slot, { ItemKind::Weapon, weapon, 0 }, false))
            return false;
        auto& selected = held[slot].Equipped;
        if (weapon != selected)
        {
            reloads[slot] = {};
            selected = weapon;
        }
        return true;
    }

    void Armory::StartReload(std::uint8_t slot, bool launch) noexcept
    {
        auto& gear = held[slot];
        const auto id = gear.Equipped;
        const auto* db = black::WeaponDatabase::Get();
        const auto* entry = db ? db->Definition(id) : nullptr;
        if (!entry || !entry->Optics || !gear.Items.Has({ ItemKind::Weapon, id, 0 }))
            return;
        const auto& mode = *entry->Optics;
        const auto pool = mode.AmmoKind;
        if (pool >= Inventory::AmmoCount || gear.Items.Loaded(id) >= mode.MagazineSize)
            return;
        const auto* actions = library.Find(id, entry->Name);
        if (!actions)
            return;
        if (settings.Unlimited().value_or(black::World::Get()->SilverWeapons != 0))
            gear.Items.Refill(pool, mode.MagazineSize);
        if (gear.Items.Reserve(pool))
            reloads[slot].Begin(id, pool, mode.MagazineSize, *actions, launch, time);
    }

    bool Armory::HandleReload(std::uint8_t slot, bool request, bool interrupt) noexcept
    {
        if (!running || slot >= Capacity || !owners[slot])
            return false;
        auto& reload = reloads[slot];
        if (request && !reload.Active())
            StartReload(slot, false);
        if (interrupt)
            reload.Interrupt();
        return reload.Active();
    }

    bool Armory::Issue(std::uint8_t slot, Item item, std::uint32_t reserve) noexcept
    {
        if (!Balance(slot) || !held[slot].Items.Credit(item))
            return false;
        if (item.Kind == ItemKind::Weapon)
            held[slot].Items.SetSecondary(item.ID, reserve);
        return true;
    }

    std::optional<Item> Armory::Offer(std::uint8_t slot, const Parcel& parcel) const noexcept
    {
        const auto* balance = Balance(slot);
        if (!balance)
            return {};
        // Resolve a full catalog box before applying the owner's remaining balance.
        auto catalog = parcel;
        catalog.Dropped = false;
        const auto cost = Contents(catalog);
        if (!cost || cost->Variant(**black::PickupManager::Current) != parcel.Variant)
            return {};
        return balance->Offer(*cost, held[slot].Equipped, held[slot].Fitted);
    }

    std::optional<Collection> Armory::Plan(std::uint8_t slot, const Parcel& parcel) const noexcept
    {
        const auto* balance = Balance(slot);
        const auto item = Contents(parcel);
        const auto* world = black::World::Get();
        if (!balance || !item || !world)
            return {};
        const auto limit = item->Kind == ItemKind::Ammo ? black::Inventory::Limits.Get()[item->ID] : 0;
        return balance->Plan(*item, held[slot].Equipped, world->Local.Carried.GetSlots().size(), limit);
    }

    bool Armory::Collect(std::uint8_t slot, const Parcel& parcel, const Collection& plan, std::uint32_t secondary) noexcept
    {
        if (Plan(slot, parcel) != plan)
            return false;
        auto& gear = held[slot];
        if (plan.Replace && !Deposit(slot, *plan.Replace, true))
            return false;
        if (!Issue(slot, plan.Gain, secondary))
        {
            if (plan.Replace && Issue(slot, *plan.Replace, plan.Secondary))
                gear.Equipped = plan.Replace->ID;
            return false;
        }
        if (plan.Gain.Kind == ItemKind::Weapon)
        {
            gear.Equipped = plan.Gain.ID;
            reloads[slot] = {};
        }
        return true;
    }

    bool Armory::Ready(std::uint8_t slot) const noexcept
    {
        return running && slot < Capacity && !reloads[slot].Active() && clocks[slot].Ready(owners[slot], time);
    }

    bool Armory::Use(std::uint8_t slot, protocol::Action action, unsigned weapon, bool suppressed) noexcept
    {
        if (!Ready(slot) || weapon >= Inventory::WeaponCount || held[slot].Equipped != weapon)
            return false;
        const auto* db = black::WeaponDatabase::Get();
        const auto* entry = db ? db->Definition(weapon) : nullptr;
        if (!entry || !entry->Optics)
            return false;
        const auto mode = action == protocol::Action::Secondary ? entry->Optics->Secondary : entry->Optics;
        if (!mode)
            return false;
        // Reserve the clock only if the corresponding debit succeeds. All buttons
        // share one recovery, so switching modes cannot stack attacks on a tick.
        auto next = clocks[slot];
        float interval = mode->Player.ShotInterval;
        if (action == protocol::Action::Throw)
            interval = 1.f;
        if (action == protocol::Action::Strike)
            interval = .35f;
        if (!next.Accept(owners[slot], time, interval))
            return false;
        switch (action)
        {
        case protocol::Action::Strike:
            // A missed swing consumes its recovery time too.
            break;
        case protocol::Action::Fire:
        case protocol::Action::Launch:
            if (!Fire(slot, weapon, suppressed))
                return false;
            if (action == protocol::Action::Launch)
                StartReload(slot, true);
            break;
        case protocol::Action::Throw:
            if (!Deposit(slot, { ItemKind::Ammo, 7, 1 }, true))
                return false;
            break;
        case protocol::Action::Secondary:
            if (!held[slot].Items.Fire(weapon, true))
                return false;
            break;
        default:
            return false;
        }
        clocks[slot] = next;
        return true;
    }

    bool Armory::Deposit(std::uint8_t slot, Item item, bool commit) noexcept
    {
        if (slot >= Capacity || !owners[slot] || !settings.Get())
            return false;
        auto& gear = held[slot];
        if (!commit)
            return gear.Items.Has(item);
        if (!gear.Items.Spend(item))
            return false;
        if (item.Kind == ItemKind::Weapon || item.Kind == ItemKind::Suppressor)
            gear.Fitted &= ~(1u << item.ID);
        if (item.Kind == ItemKind::Weapon && gear.Equipped == item.ID)
        {
            reloads[slot] = {};
            gear.Equipped = Inventory::WeaponCount;
        }
        return true;
    }

    bool Armory::Fire(std::uint8_t slot, unsigned weapon, bool suppressed) noexcept
    {
        if (weapon >= Inventory::WeaponCount)
            return false;
        const auto id = static_cast<std::uint8_t>(weapon);
        if (!Deposit(slot, { ItemKind::Weapon, id, 0 }, false) ||
            (suppressed && !Deposit(slot, { ItemKind::Suppressor, id, 1 }, false)))
            return false;
        const auto* db = black::WeaponDatabase::Get();
        const auto* entry = db ? db->Definition(weapon) : nullptr;
        if (!entry || !entry->Optics || entry->Optics->AmmoKind >= Inventory::AmmoCount)
            return false;
        const auto pool = entry->Optics->AmmoKind;
        if (!held[slot].Items.Fire(weapon))
            return false;
        // BLACK replenishes a magazine's worth after a player shot at 0x1EFC15.
        if (settings.Unlimited().value_or(black::World::Get()->SilverWeapons != 0))
            held[slot].Items.Refill(pool, entry->Optics->MagazineSize);
        return true;
    }

    std::optional<Item> Armory::Contents(const Parcel& parcel) noexcept
    {
        const auto manager = *black::PickupManager::Current;
        const auto catalog = manager ? manager->Catalog : nullptr;
        const auto index = parcel.Variant;
        if (!catalog)
            return {};
        switch (parcel.Kind)
        {
        case ItemKind::Kit:
            if (!index && catalog->Counts[2])
                return Item{ ItemKind::Kit, 0, 1 };
            break;
        case ItemKind::Weapon:
            if (index < catalog->Counts[0] && catalog->Equipment)
            {
                const auto id = catalog->Equipment[index].Weapon;
                if (id < Inventory::WeaponCount)
                    return Item{ ItemKind::Weapon, static_cast<std::uint8_t>(id), parcel.Amount };
            }
            break;
        case ItemKind::Ammo:
            if (index < catalog->Counts[1] && catalog->Ammunition)
            {
                const auto& box = catalog->Ammunition[index];
                if (box.Pool < Inventory::AmmoCount)
                    return Item{ ItemKind::Ammo, static_cast<std::uint8_t>(box.Pool), parcel.Dropped ? parcel.Amount : box.Rounds };
            }
            break;
        case ItemKind::Suppressor:
            for (std::uint8_t id = 0; id < Inventory::WeaponCount; ++id)
            {
                const Item attachment{ ItemKind::Suppressor, id, 1 };
                if (attachment.Variant(*manager) == index)
                    return attachment;
            }
            break;
        }
        return {};
    }
}
