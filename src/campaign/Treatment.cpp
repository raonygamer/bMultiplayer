#include <multiplayer/campaign/Treatment.hpp>

#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/Health.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/Character.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

namespace multiplayer::campaign
{
    namespace
    {
        using bjit::guest::Register;
        using foundry::game::CodeSite;

        /// Limits HUD suppression to one server-owned player during a synchronous call.
        struct PatientScope
        {
            std::uint32_t& Active; ///< Address shared with the presentation hooks.

            /// Leave local kit effects untouched even if a hook unwinds.
            ~PatientScope()
            {
                Active = 0;
            }
        };

        /// ECX still holds the player on either path through TakeHealthPack.
        constexpr CodeSite PouchFull = { { 0x001EA6BB }, "6A 01 6A 00 BE 35 00 00 00 E8 ? ? ? ? 32 C0 5E C3" };
        /// The incremented count has already been stored and EDI is saved.
        constexpr CodeSite PouchCount = { { 0x001EA6DF }, "81 C6 C9 38 00 00 E8 ? ? ? ? 50 6A 01 6A 00" };
        /// EAX contains the nonzero new count. Test it, pop EDI, and take the success return.
        constexpr CodeSite Accepted = { { 0x001EA70C }, "85 C0 5F 75 0D 6A 01 50 BE 13 00 00 00 E8 ? ? ? ? B0 01 5E C3" };
        /// EDI remains the patient after the native health setter on either path.
        constexpr CodeSite PickupPrompt = { { 0x001EA79F }, "6A 01 6A 00 BE 12 00 00 00 E8" };
        /// The carried-kit sound and message use the local HUD even for another character.
        constexpr CodeSite KitSound = { { 0x001EA81F }, "8B 15 ? ? ? ? 8B 8A C8 D3 00 00 8B 71 30" };
        /// Retain BLACK's decrement of [EDI + 0x8E1] without entering either HUD call.
        constexpr CodeSite Spend = { { 0x001EA852 }, "8A 97 E1 08 00 00 8B 35 ? ? ? ? FE CA 8A C2 88 97 E1 08 00 00" };
        /// EDI is about to be reused for the displayed pack count.
        constexpr CodeSite KitCount = { { 0x001EA868 }, "0F BE F8 81 C6 C9 38 00 00 E8" };
        /// Both paths arrive with no temporary arguments on the stack after suppressing the HUD.
        constexpr CodeSite Return = { { 0x001EA88A }, "5F 5E 83 C4 08 C2 04 00" };
    }

    Treatment::~Treatment()
    {
        for (const auto& record : records)
            foundry::GAllocator::Free(record.Storage);
    }

    bool Treatment::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { PouchFull, RefuseKit, PouchCount, Accepted, PickupPrompt, KitSound, Spend, KitCount, Return };
        if (!black::Character::TakeHealthPack || !black::Character::UseHealthPack ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "server first aid", Sites))
            return false;
        const auto skip = [this, &hooks](const CodeSite& from, const CodeSite& to, Register target)
        {
            hooks.HookInstruction(from.Address, [this, target, resume = to.Address](bjit::hook::InstructionContext& cpu)
            {
                if (active && cpu.GetRegister(target) == active)
                    cpu.ContinueAt(resume);
            });
        };
        skip(PouchFull, RefuseKit, Register::ECX);
        skip(PouchCount, Accepted, Register::ECX);
        skip(PickupPrompt, Return, Register::EDI);
        skip(KitSound, Spend, Register::EDI);
        skip(KitCount, Return, Register::EDI);
        return true;
    }

    foundry::GPointer<black::Character> Treatment::Player(std::uint8_t slot, std::uint32_t member, const Health& points)
    {
        if (!slot || slot >= Capacity || !member || active || !(points.Remaining() > 0))
            return nullptr;

        // A squad actor has only 0x3C0 bytes. BLACK reads the pouch in the player-only tail.
        // These records never enter the AI, collision, renderer or local player lists.
        auto& record = records[slot];
        constexpr std::uint32_t Mask = 15;
        if (!record.Storage)
        {
            record.Storage = foundry::GAllocator::Allocate(sizeof(black::Character) + Mask);
            if (!record.Storage)
                return nullptr;
        }
        const foundry::GPointer<black::Character> patient((record.Storage.GetAddress() + Mask) & ~Mask);
        if (record.Owner != member)
        {
            *patient = {};
            patient->Type = black::Character::Player;
            record.Owner = member;
        }
        // Only the current authoritative values enter the native call. The network
        // request contains neither the health to grant nor the number of packs.
        patient->Health = points.Remaining();
        return patient;
    }

    foundry::GPointer<black::Character> Treatment::Prepare(std::uint8_t slot, std::uint32_t member, const Health& points, const Armory& supplies)
    {
        const auto* stock = supplies.Balance(slot);
        if (!stock || stock->Packs() > black::Character::HealthPackLimit)
            return nullptr;
        const auto patient = Player(slot, member, points);
        if (!patient)
            return nullptr;
        patient->HealthPacks = static_cast<std::uint8_t>(stock->Packs());
        return patient;
    }

    bool Treatment::CanCarry(std::uint8_t slot, std::uint32_t member, const Health& points, const Armory& supplies)
    {
        const auto patient = Prepare(slot, member, points, supplies);
        if (!patient)
            return false;
        const auto count = patient->HealthPacks;
        const PatientScope scope = { active };
        active = patient.GetAddress();
        // Only the reserved grant's receipt can change the actual inventory.
        return black::Character::TakeHealthPack(patient) && patient->HealthPacks == count + 1;
    }

    bool Treatment::Apply(std::uint8_t slot, std::uint32_t member, Health& points, Armory& supplies, bool small)
    {
        if (!points.Injured())
            return false;
        const auto patient = Prepare(slot, member, points, supplies);
        if (!patient || (!small && !patient->HealthPacks))
            return false;
        const float before = patient->Health;
        const auto count = patient->HealthPacks;
        {
            const PatientScope scope = { active };
            active = patient.GetAddress();
            black::Character::UseHealthPack(patient, small ? black::Character::SmallPack : black::Character::CarriedPack);
        }
        if (patient->HealthPacks != count - (small ? 0u : 1u))
            return false;
        return points.ApplyTreatment(before, patient->Health, [&]
        {
            return small || supplies.Deposit(slot, { ItemKind::Kit, 0, 1 }, true);
        });
    }
}
