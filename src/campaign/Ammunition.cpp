#include <multiplayer/campaign/Ammunition.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/Character.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

namespace multiplayer::campaign
{
    namespace
    {
        using bjit::guest::Register;
        using bjit::hook::InstructionContext;
        using foundry::GPointer;
        using foundry::game::CodeSite;

        /// @note The weapon in EBP owns the magazine. CL or AL holds the retail refill decision.
        constexpr CodeSite Shot = { { 0x001EFC15 }, "84 C9 74 11 8B 48 64 8B 95 FC 00 00 00 66 8B 40 60" };
        constexpr CodeSite Empty = { { 0x001EFCE5 }, "84 C0 74 09 66 8B 41 60 66 89 06 EB 14" }; ///< AL after the last round.
        /// @note The HUD tests DL on creation and AL when refreshing the reserve display.
        constexpr CodeSite Display = { { 0x0012CEF0 }, "84 D2 74 05 B8 E7 03 00 00 3D E7 03 00 00" };
        constexpr CodeSite Refresh = { { 0x0013A94D }, "84 C0 74 07 B9 E7 03 00 00 EB 3C 0F BE 87 40 01 00 00" }; ///< Unlimited reserve reads 999.
        /// @note Before the manual reload test, ECX is the mode and EBP is the weapon.
        constexpr CodeSite Reload = { { 0x001EF4D7 }, "66 83 3C 56 00 76 1A 0F BF 40 18 3B 41 60" };

        /// @param cpu Title context at the test.
        /// @param reg Register with the decision in the low byte.
        /// @param rule Replacement, retaining BLACK's decision in the absence of an override.
        void Decide(InstructionContext& cpu, Register reg, RuleMode rule) noexcept
        {
            if (rule == RuleMode::Campaign)
                return;
            auto& result = cpu.GetRegister(reg);
            result = (result & ~0xFFu) | static_cast<unsigned>(rule == RuleMode::On);
        }

        /// @param carried Owner's inventory.
        /// @param mode Definition for this weapon.
        /// @return Whether the reserve would grow, preserving any surplus rounds.
        bool CanSupply(const black::Inventory& carried, const black::WeaponOptics& mode) noexcept
        {
            return NeedsRefill(mode.AmmoKind, mode.MagazineSize, carried.Ammo);
        }
    }

    void Ammunition::SetDefaults(RuleMode player, RuleMode soldiers) noexcept
    {
        profile.store(player, std::memory_order_relaxed);
        ai.store(soldiers, std::memory_order_relaxed);
    }

    void Ammunition::SetOverride(std::optional<bool> rule) noexcept
    {
        server.store(!rule ? RuleMode::Campaign : *rule ? RuleMode::On
                                                        : RuleMode::Off,
                     std::memory_order_relaxed);
    }

    RuleMode Ammunition::PlayerRule() const noexcept
    {
        const auto forced = server.load(std::memory_order_relaxed);
        return forced == RuleMode::Campaign ? profile.load(std::memory_order_relaxed) : forced;
    }

    bool Ammunition::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Shot, Empty, Display, Refresh, Reload };
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "reserve ammunition", Sites))
            return false;
        const auto refill = [this](InstructionContext& cpu, Register reg)
        {
            const GPointer<const black::WeaponInstance> weapon(cpu.GetRegister(Register::EBP));
            if (!weapon || !weapon->Owner || weapon->Owner->Type != black::Character::Player)
                return Decide(cpu, reg, ai.load(std::memory_order_relaxed));
            auto rule = PlayerRule();
            if (rule == RuleMode::On && (!weapon->Optics || !CanSupply(weapon->Owner->Carried, *weapon->Optics)))
                rule = RuleMode::Off;
            Decide(cpu, reg, rule);
        };
        hooks.HookInstruction(Shot.Address, [refill](InstructionContext& cpu)
        {
            refill(cpu, Register::ECX);
        });
        hooks.HookInstruction(Empty.Address, [refill](InstructionContext& cpu)
        {
            refill(cpu, Register::EAX);
        });
        hooks.HookInstruction(Display.Address, [this](InstructionContext& cpu)
        {
            Decide(cpu, Register::EDX, PlayerRule());
        });
        hooks.HookInstruction(Refresh.Address, [this](InstructionContext& cpu)
        {
            Decide(cpu, Register::EAX, PlayerRule());
        });
        hooks.HookInstruction(Reload.Address, [this](InstructionContext& cpu)
        {
            if (PlayerRule() != RuleMode::On)
                return;
            const GPointer<black::WeaponInstance> weapon(cpu.GetRegister(Register::EBP));
            const GPointer<const black::WeaponOptics> mode(cpu.GetRegister(Register::ECX));
            if (!weapon || !mode || !weapon->Primary || !weapon->Owner || weapon->Owner->Type != black::Character::Player || weapon->Primary->Rounds >= mode->MagazineSize)
                return;
            auto& carried = weapon->Owner->Carried;
            if (CanSupply(carried, *mode))
            {
                carried.Ammo[mode->AmmoKind] = static_cast<std::uint16_t>(mode->MagazineSize);
                weapon->Empty = 0;
            }
        });
        return true;
    }
}
