#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/WeaponOrder.hpp>
#include <multiplayer/session/Session.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/CombatFrames.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/fixes/WeaponPool.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

#include <algorithm>
#include <bit>

namespace multiplayer::campaign
{
    namespace
    {
        using bjit::guest::Register;
        using bjit::hook::InstructionContext;
        using foundry::GPointer;
        using foundry::game::CodeSite;

        /// AL selects a checkpoint. Otherwise BLACK calls Loadout::SetDefault on the level start at EBP+8.
        constexpr CodeSite Respawn = { { 0x001DECD2 }, "84 C0 75 0F 8B 4D 08 51 8D B3 C0 03 00 00 E8" };
        /// Loadout::SetDefault has either returned or been skipped. EBX owns the first-person character.
        constexpr CodeSite Prepared = { { 0x001DECE5 }, "C7 83 E8 08 00 00 00 00 00 00 C7 83 E4 08 00 00 02 00 00 00" };
        /// First the resource check, then the actual allocation can replace the mission primary with a bonus.
        constexpr CodeSite CheckBonus = { { 0x001DED13 }, "74 16 8A 0D ? ? ? ? 84 C9 75 2C B8 00 80 9D 3E" };
        constexpr CodeSite CheckWeapon = { { 0x001DED4B }, "8B D0 0B D6 74 27 56 50 A1 ? ? ? ? E8" };            ///< Check ESI:EAX as selected.
        constexpr CodeSite ApplyBonus = { { 0x001DEE54 }, "80 BA B1 5C 00 00 00 74 1B 8A 15 ? ? ? ? 84 D2" };    ///< Re-select the bonus primary.
        constexpr CodeSite ApplyWeapon = { { 0x001DEE95 }, "8B 3D ? ? ? ? 51 50 8B CF E8 ? ? ? ? 88 44 24 14" }; ///< Resolve ECX:EAX unchanged.
        /// AL holds the primary definition, including the replacement at USA 0x1DEE67, before either weapon exists.
        constexpr CodeSite Primary = { { 0x001DEEA4 }, "88 44 24 14 8B 44 24 14 6A 00 50 53 C6 44 24 1C FF E8" };

        /// EBX is still the player at the join after both magazine assignments and the starting ammunition bonus.
        constexpr CodeSite Equipped = { { 0x001DF0EE }, "8B FB E8 ? ? ? ? 8B 8B 24 03 00 00 8D B3 F0 04 00 00" };

        /// @param key Packed weapon name.
        /// @return Definition index, or the catalogue limit for an absent weapon.
        std::uint8_t Definition(std::uint64_t key) noexcept
        {
            const auto* table = black::WeaponDatabase::Get();
            if (key && table)
                for (std::uint8_t i = 0; i < Inventory::WeaponCount; ++i)
                    if (const auto* weapon = table->Definition(i); weapon && weapon->Name == key)
                        return i;
            return Inventory::WeaponCount;
        }
    }

    bool Armory::Install(foundry::HookGroup& hooks, session::Session& network)
    {
        constexpr std::array Sites = { Respawn, Prepared, CheckBonus, CheckWeapon, ApplyBonus, ApplyWeapon, Primary, Equipped };
        if (!black::WeaponDatabase::Create || !black::WeaponInstance::UpdateFire || !black::Loadout::SetDefault || !black::Loadout::Save || !black::WeaponInstance::SetRounds || !black::Inventory::Limits || !black::WeaponDatabase::Current ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "mission supplies", Sites))
            return false;
        // The two trigger bytes forwarded at USA 0x1F027A select the primary
        // and alternate branches at 0x1EF3C8 and 0x1EF419. Let BLACK update
        // timers, raising, aiming and reloads while the old weapon recovers.
        hooks.HookFunction(black::WeaponInstance::UpdateFire, [&network](auto& original, GPointer<black::WeaponInstance> weapon, std::uint32_t primary, std::uint32_t alternate, auto... rest)
        {
            if ((primary || alternate) && network.GetRoom().Mode == Role::Guest && weapon && weapon->Owner &&
                weapon->Owner->Type == black::Character::Player && !network.CanPredictFire(weapon->ID))
            {
                primary = 0;
                alternate = 0;
            }
            original(weapon, primary, alternate, rest...);
        });
        hooks.HookFunction(black::Loadout::Save, [this, &network](auto& original, GPointer<black::Loadout> loadout, std::uint32_t checkpoint)
        {
            original(loadout, checkpoint);
            const auto* world = black::World::Get();
            if (!world || !host || host != network.GetParticipant(0) || network.GetRoom().Mode != Role::Host ||
                loadout.Get() != &world->Local.Checkpoint || issued != spawn)
                return;
            for (auto& record : inventory)
                if (record.Owner)
                    record.Saved = record.Held;
        });
        hooks.HookInstruction(Respawn.Address, [this, &network](InstructionContext& cpu)
        {
            retry = (cpu.GetRegister(Register::EAX) & 255u) != 0;
            restoring.reset();
            const auto* world = black::World::Get();
            if (retry && world && host && network.GetRoom().Mode == Role::Host &&
                network.GetParticipant(0) == host && startLevel == world->Level && starting.Items.Count())
                return;
            starting = {};
            startLevel = world ? world->Level : 255;
            if (!retry || network.GetRoom().Mode == Role::Guest)
                return;
            // A checkpoint can be the first mission opened in this process. Ask
            // BLACK for the original issue, independent of the host's saved gear.
            const auto start = GPointer<const black::RespawnFrame>(cpu.GetRegister(Register::EBP))->Start;
            if (!world || !start)
                return;
            const auto issue = foundry::GAllocator::Allocate<black::Loadout>();
            if (!issue)
                return;
            *issue = {};
            black::Loadout::SetDefault(issue, start);
            const auto primary = world->BonusM16A2 ? *black::ResourceKey::Encode("BG1_BNS") : issue->Weapons[0];
            MakeKit(*issue, Definition(primary), world->BonusM16A2);
            foundry::GAllocator::Free(issue);
        });
        hooks.HookInstruction(Prepared.Address, [this, &network](InstructionContext& cpu)
        {
            if (network.GetRoom().Mode != Role::Guest)
                return;
            const auto* state = network.EquipmentForSpawn(retry);
            const auto* world = black::World::Get();
            const GPointer<black::Character> actor(cpu.GetRegister(Register::EBX));
            if (state && world && actor && actor.Get() == &world->Local)
                Restore(actor->Checkpoint, *state);
        });
        hooks.HookInstruction(CheckBonus.Address, [this](InstructionContext& cpu)
        {
            if (restoring)
                cpu.ContinueAt(CheckWeapon.Address);
        });
        hooks.HookInstruction(ApplyBonus.Address, [this](InstructionContext& cpu)
        {
            if (restoring)
                cpu.ContinueAt(ApplyWeapon.Address);
        });
        hooks.HookInstruction(Primary.Address, [this](InstructionContext& cpu)
        {
            const auto* world = black::World::Get();
            const GPointer<const black::Character> actor(cpu.GetRegister(Register::EBX));
            if (!world || !actor || actor.Get() != &world->Local)
                return;
            if (!retry)
                MakeKit(actor->Checkpoint, static_cast<std::uint8_t>(cpu.GetRegister(Register::EAX)), world->BonusM16A2);
            if (!++spawn)
                ++spawn;
        });
        hooks.HookInstruction(Equipped.Address, [this, &network](InstructionContext& cpu)
        {
            if (!restoring)
                return;
            const auto* world = black::World::Get();
            const GPointer<black::Character> actor(cpu.GetRegister(Register::EBX));
            if (network.GetRoom().Mode == Role::Guest && world && actor && actor.Get() == &world->Local)
                FinishRestore(*actor);
            restoring.reset();
        });
        return true;
    }

    void Armory::Restore(black::Loadout& issue, const protocol::Equipment& state) noexcept
    {
        const auto* db = black::WeaponDatabase::Get();
        if (!db || !state.Weapons || !state.Valid())
            return;
        // BLACK builds both resource lists before allocating either gun. Resolve
        // every name first so an absent definition leaves the native issue intact.
        std::array<std::uint64_t, 2> names = {};
        std::array<std::uint32_t, 2> rounds = {};
        std::array<std::uint8_t, 2> owned = {}, fitted = {};
        const WeaponOrder order(state, { Definition(issue.Weapons[0]), Definition(issue.Weapons[1]) });
        const auto weapons = order.Weapons();
        for (std::size_t i = 0; i < weapons.size() && i < names.size(); ++i)
        {
            const auto id = weapons[i];
            const auto* entry = db->Definition(id);
            if (!entry || !entry->Optics)
                return;
            names[i] = entry->Name;
            rounds[i] = std::min<std::uint32_t>(state.Loaded[id], entry->Optics->MagazineSize);
            owned[i] = (state.Owned >> id) & 1u;
            fitted[i] = (state.Fitted >> id) & 1u;
        }
        issue.Weapons = names;
        issue.Rounds = rounds;
        issue.Owned = owned;
        issue.Suppressed = fitted;
        issue.HealthPacks = state.Packs;
        std::ranges::copy(state.Loose, issue.Ammo.begin());
        restoring = state;
    }

    void Armory::FinishRestore(black::Character& actor)
    {
        const auto db = *black::WeaponDatabase::Current;
        if (!db)
            return;
        auto remaining = restoring->Weapons;
        const auto slots = actor.Carried.GetSlots();
        for (const auto gun : slots)
        {
            if (!gun || gun->ID >= Inventory::WeaponCount || !(remaining & (1u << gun->ID)))
                continue;
            remaining &= ~(1u << gun->ID);
            if (gun->Secondary)
                gun->Secondary->Reserve = restoring->Alternate[gun->ID];
        }
        // Never substitute a waiting weapon for a native allocation that
        // failed. BLACK owns those two slots and the attached animation state.
        for (auto i = actor.Checkpoint.Weapons.size(); remaining && i < slots.size(); ++i)
        {
            if (slots[i])
                continue;
            const auto id = static_cast<unsigned>(std::countr_zero(remaining));
            if (!foundry::fixes::WeaponPool::Prepare(*db, id))
                return;
            const auto gun = black::WeaponDatabase::Create(db, GPointer<black::Character>::Of(&actor), id, 0u);
            if (!gun)
                return;
            slots[i] = gun;
            gun->Suppressed = (restoring->Fitted >> id) & 1u;
            if (gun->Secondary)
                gun->Secondary->Reserve = restoring->Alternate[id];
            black::WeaponInstance::SetRounds(gun, std::min<std::uint32_t>(restoring->Loaded[id], gun->Optics->MagazineSize));
            remaining &= ~(1u << id);
        }
    }

    void Armory::MakeKit(const black::Loadout& issue, std::uint8_t primary, bool bonus) noexcept
    {
        const auto* db = black::WeaponDatabase::Get();
        if (!db)
            return;
        auto& kit = starting.Items;
        // USA 0x1DF006 bounds each pool separately. A magazine is not part of the loose supply.
        for (std::uint8_t i = 0; i < issue.Ammo.size(); ++i)
        {
            const auto rounds = std::min<std::uint32_t>(issue.Ammo[i], black::Inventory::Limits.Get()[i]);
            if (rounds)
                kit.Credit({ ItemKind::Ammo, i, static_cast<std::uint16_t>(rounds) });
        }
        if (issue.HealthPacks && issue.HealthPacks <= black::Character::HealthPackLimit)
            kit.Credit({ ItemKind::Kit, 0, static_cast<std::uint16_t>(issue.HealthPacks) });
        for (unsigned i = 0; i < issue.Weapons.size(); ++i)
        {
            const auto id = i ? Definition(issue.Weapons[i]) : primary;
            const auto* entry = db->Definition(id);
            if (!entry || !entry->Optics || id >= Inventory::WeaponCount ||
                !kit.Credit({ ItemKind::Weapon, id, static_cast<std::uint16_t>(issue.Rounds[i]) }))
                continue;
            if (!i)
                starting.Equipped = id;
            if (entry->Optics->Secondary)
                kit.SetSecondary(id, entry->Optics->Secondary->Burst);
            if (issue.Owned[i] || (!i && bonus))
            {
                kit.Credit({ ItemKind::Suppressor, id, 1 });
                if (issue.Suppressed[i])
                    starting.Fitted |= 1u << id;
            }
        }
    }
}
