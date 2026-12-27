#include <multiplayer/campaign/Armory.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/PickupManager.hpp>
#include <foundry/black/Weapon.hpp>

#include <cmath>

namespace multiplayer::campaign
{
    Armory::Armory(const RoomSettings& options) noexcept :
        settings(options)
    {
    }

    unsigned Armory::Pool(unsigned weapon) noexcept
    {
        const auto* db = black::WeaponDatabase::Current ? black::WeaponDatabase::Get() : nullptr;
        const auto* entry = db && weapon < Inventory::WeaponCount ? db->Definition(weapon) : nullptr;
        return entry && entry->Optics ? entry->Optics->AmmoKind : Stock::NoPool;
    }

    void Armory::Update(const API& network, const Player& local) noexcept
    {
        running = false;
        const auto owner = network.GetRoom().Mode == Role::Host ? network.GetParticipant(0) : 0;
        if (owner != host || (owner && load != local.Load))
        {
            owners = {};
            clocks = {};
            time = 0;
            starting = {};
            host = owner;
            load = local.Load;
            issued = false;
        }
        if (!owner || !local.Ready || !local.InMission || !settings.Get())
            return;
        const auto* world = black::World::Get();
        if (!world || !(world->Timer.Time >= 0 && world->Timer.Time < 1.e8f))
            return;
        const auto now = static_cast<std::uint64_t>(std::round(static_cast<double>(world->Timer.Time) * 1000.));
        if (now < time)
            clocks = {};
        time = now;
        running = local.Playing;
        if (!issued)
        {
            if (!world->Local.Carried.Weapon && !local.Playing)
                return;
            const auto initial = Inventory::Read(world->Local);
            for (std::size_t i = 0; i < initial.Count; ++i)
            {
                const auto& item = initial.Items[i];
                starting.Credit(item, item.Kind == ItemKind::Weapon ? Pool(item.ID) : Stock::NoPool);
            }
            // USA 0x1EFEE7 decrements WeaponInstance::Secondary->Reserve separately.
            for (const auto weapon : world->Local.Carried.GetSlots())
                if (weapon && weapon->Secondary)
                    starting.SetSecondary(weapon->ID, weapon->Secondary->Reserve);
            issued = true;
        }
        starting.Observe(*settings.Get());
        for (std::uint8_t i = 1; i < Capacity; ++i)
        {
            const auto peer = network.GetParticipant(i);
            if (peer != owners[i])
            {
                owners[i] = peer;
                held[i] = starting;
            }
            if (peer)
                held[i].Observe(*settings.Get());
        }
    }

    void Armory::Issue(std::uint8_t slot, Item item, std::uint32_t reserve) noexcept
    {
        if (slot >= Capacity || !owners[slot])
            return;
        held[slot].Credit(item, item.Kind == ItemKind::Weapon ? Pool(item.ID) : Stock::NoPool);
        if (item.Kind == ItemKind::Weapon && reserve)
            held[slot].SetSecondary(item.ID, reserve);
    }

    bool Armory::Ready(std::uint8_t slot) const noexcept
    {
        return running && slot < Capacity && clocks[slot].Ready(owners[slot], time);
    }

    bool Armory::Use(std::uint8_t slot, protocol::Action action, unsigned weapon, bool suppressed) noexcept
    {
        if (!Ready(slot) || weapon >= Inventory::WeaponCount)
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
            break;
        case protocol::Action::Throw:
            if (!Deposit(slot, { ItemKind::Ammo, 7, 1 }, true))
                return false;
            break;
        case protocol::Action::Secondary:
            if (!held[slot].FireSecondary(weapon))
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
        const auto pool = item.Kind == ItemKind::Weapon ? Pool(item.ID) : Stock::NoPool;
        auto& stock = held[slot];
        return commit ? stock.Spend(item, pool, *settings.Get()) : stock.Has(item, pool, *settings.Get());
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
        if (!Deposit(slot, { ItemKind::Ammo, static_cast<std::uint8_t>(pool), 1 }, true))
            return false;
        // BLACK replenishes a magazine's worth after a player shot at 0x1EFC15.
        if (settings.Unlimited().value_or(black::World::Get()->SilverWeapons != 0))
            held[slot].Refill(pool, entry->Optics->MagazineSize);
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
