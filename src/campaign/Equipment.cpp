#include <multiplayer/campaign/Armory.hpp>

#include <multiplayer/session/Session.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/Weapon.hpp>

#include <algorithm>
#include <bit>
#include <limits>

namespace multiplayer::campaign
{
    static_assert(protocol::Equipment::WeaponCount == Inventory::WeaponCount && protocol::Equipment::AmmoCount == Inventory::AmmoCount);
    static_assert(black::Character::HealthPackLimit == 3);

    protocol::Equipment Armory::Equipment::Report() const noexcept
    {
        protocol::Equipment result;
        result.Packs = static_cast<std::uint8_t>(Items.Packs());
        for (unsigned i = 0; i < result.Loose.size(); ++i)
            result.Loose[i] = static_cast<std::uint16_t>(Items.Reserve(i));
        for (std::uint8_t id = 0; id < Inventory::WeaponCount; ++id)
        {
            if (Items.Has({ ItemKind::Suppressor, id, 1 }))
                result.Owned |= 1u << id;
            if (!Items.Has({ ItemKind::Weapon, id, 0 }))
                continue;
            result.Weapons |= 1u << id;
            result.Loaded[id] = static_cast<std::uint16_t>(Items.Loaded(id));
            result.Alternate[id] = static_cast<std::uint16_t>(std::min<unsigned>(Items.Secondary(id), std::numeric_limits<std::uint16_t>::max()));
            if (id == Equipped)
                result.Selected = id + 1;
        }
        result.Fitted = Fitted & result.Weapons & result.Owned;
        return result;
    }

    bool Armory::Restore(black::Loadout& issue, const protocol::Equipment& state) noexcept
    {
        const auto* db = black::WeaponDatabase::Get();
        if (!db || !state.Weapons || !state.Valid())
            return false;
        // BLACK builds both resource lists before allocating either gun. Resolve
        // every name first so an absent definition leaves the native issue intact.
        std::array<std::uint64_t, 2> names = {};
        std::array<std::uint32_t, 2> rounds = {};
        std::array<std::uint8_t, 2> owned = {}, fitted = {};
        auto remaining = state.Weapons;
        for (unsigned i = 0; remaining && i < issue.Weapons.size(); ++i)
        {
            const auto id = !i && state.Selected ? state.Selected - 1 : std::countr_zero(remaining);
            const auto* entry = db->Definition(id);
            if (!entry || !entry->Optics)
                return false;
            names[i] = entry->Name;
            rounds[i] = std::min<std::uint32_t>(state.Loaded[id], entry->Optics->MagazineSize);
            owned[i] = (state.Owned >> id) & 1u;
            fitted[i] = (state.Fitted >> id) & 1u;
            remaining &= ~(1u << id);
        }
        issue.Weapons = names;
        issue.Rounds = rounds;
        issue.Owned = owned;
        issue.Suppressed = fitted;
        issue.HealthPacks = state.Packs;
        std::ranges::copy(state.Loose, issue.Ammo.begin());
        return true;
    }

    void Armory::Synchronize(session::Session& network, const Player& local, bool transferring)
    {
        if (!local.Ready || !local.InMission)
            return;
        const auto room = network.GetRoom();
        if (room.Mode == Role::Host && host && issued == spawn && spawn)
        {
            for (std::uint8_t i = 1; i < room.RouteLimit(); ++i)
            {
                const auto* owner = active[i];
                if (!owner || owner->Owner != network.GetMember(i).ID)
                    continue;
                auto record = owner->Held.Report();
                if (owner->Restored)
                    record.Flags |= protocol::Equipment::Restored;
                // BLACK keeps its wait on each weapon. The server keeps a shared
                // clock so a switch cannot bypass a shot already in progress.
                if (record.Selected && owner->LastUsed != owner->Held.Equipped && !owner->Clock.Ready(owner->Owner, time))
                    record.Flags |= protocol::Equipment::Recovering;
                if (owner->Loading.Active())
                    record.Flags |= protocol::Equipment::Reloading;
                network.PublishEquipment(i, record);
                if (owner->Saved)
                    network.PublishEquipment(i, owner->Saved->Report(), true);
            }
            return;
        }
        if (room.Mode != Role::Guest || !local.Playing || local.Joining || local.Down || transferring || (local.Stance & Player::Action))
            return;
        const auto* record = network.EquipmentForPlay();
        if (!record || *record == applied)
            return;
        auto* world = black::World::Get();
        if (!world || world->Transition || world->LoadState != black::UnitSlot::Ready)
            return;
        auto& player = world->Local;
        auto& carried = player.Carried;
        if (carried.Busy || !carried.Weapon || carried.State != black::Inventory::Activity::None || carried.Weapon->State)
            return;
        // Corrections are private quantities. Native pickup and equip routines
        // alone create instances and control the first-person animation.
        for (unsigned i = 0; i < carried.Ammo.size(); ++i)
            carried.Ammo[i] = std::min(record->Loose[i], black::Inventory::Limits.Get()[i]);
        for (const auto gun : carried.GetSlots())
        {
            if (!gun || gun->ID >= Inventory::WeaponCount || !gun->Primary || !gun->Optics || !(record->Weapons & (1u << gun->ID)))
                continue;
            const auto amount = std::min<unsigned>(record->Loaded[gun->ID], gun->Optics->MagazineSize);
            const auto pool = gun->Optics->AmmoKind;
            if (gun->InventoryOwner && pool < carried.Ammo.size() &&
                (gun->Primary->Rounds != amount || bool(gun->Empty) != (!amount && !carried.Ammo[pool])))
                black::WeaponInstance::SetRounds(gun, amount);
            if (gun->Secondary)
                gun->Secondary->Reserve = record->Alternate[gun->ID];
        }
        if (carried.Suppressors)
            for (unsigned i = 0; i < carried.SuppressorCount && i < Inventory::WeaponCount; ++i)
                carried.Suppressors[i] = (record->Owned >> i) & 1u;
        player.HealthPacks = record->Packs;
        applied = *record;
    }
}
