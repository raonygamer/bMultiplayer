#include <multiplayer/campaign/Armory.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

#include <algorithm>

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
        /// AL holds the primary definition, including the replacement at USA 0x1DEE67, before either weapon exists.
        constexpr CodeSite Primary = { { 0x001DEEA4 }, "88 44 24 14 8B 44 24 14 6A 00 50 53 C6 44 24 1C FF E8" };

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

    bool Armory::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Respawn, Primary };
        if (!black::Loadout::SetDefault || !black::Inventory::Limits || !black::WeaponDatabase::Current ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "mission supplies", Sites))
            return false;
        hooks.HookInstruction(Respawn.Address, [this](InstructionContext& cpu)
        {
            retry = (cpu.GetRegister(Register::EAX) & 255u) != 0;
            starting = {};
            if (!retry)
                return;
            // A checkpoint can be the first mission opened in this process. Ask
            // BLACK for the original issue, independent of the host's saved gear.
            const auto* world = black::World::Get();
            const auto start = *GPointer<GPointer<const void>>(cpu.GetRegister(Register::EBP) + 8);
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
        return true;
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
                kit.Credit({ ItemKind::Suppressor, id, 1 });
        }
    }
}
