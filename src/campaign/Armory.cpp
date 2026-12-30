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
            for (auto& record : inventory)
            {
                if (!record.Owner)
                    continue;
                if (owner != host || !retry || !record.Saved)
                {
                    record = {};
                    continue;
                }
                record.Clock = {};
                record.Loading = {};
                record.Held = *record.Saved;
                record.Restored = true;
            }
            applied = {};
            active = {};
            time = 0;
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
            for (auto& record : inventory)
            {
                record.Clock = {};
                record.Loading = {};
            }
        }
        time = now;
        running = local.Playing;
        for (std::uint8_t i = 1; i < Capacity; ++i)
        {
            const auto member = network.GetMember(i);
            if (!member.ID)
            {
                active[i] = nullptr;
                continue;
            }
            auto& record = inventory[member.Index];
            if (record.Owner != member.ID)
            {
                record = {};
                record.Owner = member.ID;
                record.Held = starting;
            }
            else if (active[i] != &record)
                record.Restored = true;
            active[i] = &record;
            const auto* player = network.GetPlayer(i);
            if (player && player->Playing && player->Weapon && player->Weapon - 1u == record.Held.Equipped)
            {
                const auto bit = 1u << record.Held.Equipped;
                if (player->Stance & Player::Suppressed)
                    record.Held.Fitted |= bit;
                else
                    record.Held.Fitted &= ~bit;
            }
            if (!record.Loading.Active())
                continue;
            if (player && player->Down)
                record.Loading = {};
            else if (running)
                record.Loading.Step(record.Held.Items, time);
        }
    }

    const Stock* Armory::Balance(std::uint8_t slot) const noexcept
    {
        return slot < Capacity && active[slot] ? &active[slot]->Held.Items : nullptr;
    }

    bool Armory::Select(std::uint8_t slot, std::uint8_t weapon) noexcept
    {
        if (!Deposit(slot, { ItemKind::Weapon, weapon, 0 }, false))
            return false;
        auto& selected = active[slot]->Held.Equipped;
        if (weapon != selected)
        {
            active[slot]->Loading = {};
            selected = weapon;
        }
        return true;
    }

    void Armory::StartReload(std::uint8_t slot, std::optional<float> shotInterval) noexcept
    {
        auto& gear = active[slot]->Held;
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
            active[slot]->Loading.Begin(id, pool, mode.MagazineSize, *actions, time, shotInterval);
    }

    bool Armory::HandleReload(std::uint8_t slot, bool request, bool interrupt) noexcept
    {
        if (!running || slot >= Capacity || !active[slot])
            return false;
        auto& reload = active[slot]->Loading;
        if (request && !reload.Active())
            StartReload(slot);
        if (interrupt)
            reload.Interrupt();
        return reload.Active();
    }

    bool Armory::Issue(std::uint8_t slot, Item item, std::uint32_t reserve) noexcept
    {
        if (!Balance(slot) || !active[slot]->Held.Items.Credit(item))
            return false;
        if (item.Kind == ItemKind::Weapon)
            active[slot]->Held.Items.SetSecondary(item.ID, reserve);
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
        return balance->Offer(*cost, active[slot]->Held.Equipped, active[slot]->Held.Fitted);
    }

    std::optional<Collection> Armory::Plan(std::uint8_t slot, const Parcel& parcel) const noexcept
    {
        const auto* balance = Balance(slot);
        const auto item = Contents(parcel);
        const auto* world = black::World::Get();
        if (!balance || !item || !world)
            return {};
        const auto limit = item->Kind == ItemKind::Ammo ? black::Inventory::Limits.Get()[item->ID] : 0;
        return balance->Plan(*item, active[slot]->Held.Equipped, world->Local.Carried.GetSlots().size(), limit);
    }

    bool Armory::Collect(std::uint8_t slot, const Parcel& parcel, const Collection& plan, std::uint32_t secondary) noexcept
    {
        if (Plan(slot, parcel) != plan)
            return false;
        auto& gear = active[slot]->Held;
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
            active[slot]->Loading = {};
        }
        return true;
    }

    bool Armory::Ready(std::uint8_t slot) const noexcept
    {
        return running && slot < Capacity && active[slot] && !active[slot]->Loading.Active() && active[slot]->Clock.Ready(active[slot]->Owner, time);
    }

    bool Armory::Use(std::uint8_t slot, protocol::Action action, unsigned weapon, bool suppressed) noexcept
    {
        if (!Ready(slot) || weapon >= Inventory::WeaponCount || active[slot]->Held.Equipped != weapon)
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
        auto next = active[slot]->Clock;
        float interval = mode->Player.ShotInterval;
        if (action == protocol::Action::Throw)
            interval = 1.f;
        if (action == protocol::Action::Strike)
            interval = .35f;
        if (!next.Accept(active[slot]->Owner, time, interval))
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
                StartReload(slot, interval);
            break;
        case protocol::Action::Throw:
            if (!Deposit(slot, { ItemKind::Ammo, 7, 1 }, true))
                return false;
            break;
        case protocol::Action::Secondary:
            if (!active[slot]->Held.Items.Fire(weapon, true))
                return false;
            break;
        default:
            return false;
        }
        active[slot]->LastUsed = static_cast<std::uint8_t>(weapon);
        active[slot]->Clock = next;
        return true;
    }

    bool Armory::Deposit(std::uint8_t slot, Item item, bool commit) noexcept
    {
        if (slot >= Capacity || !active[slot] || !settings.Get())
            return false;
        auto& gear = active[slot]->Held;
        if (!commit)
            return gear.Items.Has(item);
        if (!gear.Items.Spend(item))
            return false;
        if (item.Kind == ItemKind::Weapon || item.Kind == ItemKind::Suppressor)
            gear.Fitted &= ~(1u << item.ID);
        if (item.Kind == ItemKind::Weapon && gear.Equipped == item.ID)
        {
            active[slot]->Loading = {};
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
        if (!active[slot]->Held.Items.Fire(weapon))
            return false;
        // BLACK replenishes a magazine's worth after a player shot at 0x1EFC15.
        if (settings.Unlimited().value_or(black::World::Get()->SilverWeapons != 0))
            active[slot]->Held.Items.Refill(pool, entry->Optics->MagazineSize);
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
