#include <multiplayer/campaign/PartnerPool.hpp>

#include <foundry/Runner.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

namespace multiplayer::campaign
{
    using black::AIBrain;
    using black::Character;
    using black::CharacterCollider;
    using foundry::GPointer;

    namespace
    {
        using bjit::guest::Register;
        using bjit::hook::InstructionContext;
        using foundry::game::CodeSite;

        /// 0x1DF440 checked the twenty inline registrations. The first argument is the new controller.
        constexpr CodeSite Full = { { 0x001DF461 }, "33 C0 5F 83 C4 08 C2 08 00 8B 87 B4 79 00" };
        /// Continue with the ordinary living list and body allocation.
        constexpr CodeSite Allocate = { { 0x001DF46A }, "8B 87 B4 79 00 00 8B 8F B8 79 00 00 3B C1 53 55" };
        /// Native allocation scans the same twenty flags. EBP points at the saved frame.
        constexpr CodeSite Find = { { 0x000DF40B }, "33 C0 8D 49 00 8A 8C 03 60 29 00 00 84 C9 74 78 40" };
        /// ESI supplies storage. BLACK constructs the fixture and installs the body-to-character mapping.
        constexpr CodeSite Attach = { { 0x000DF423 }, "8B 7D 08 E8 F5 FC FF FF 8B 4E 34 6A 04 C6 46 3C" };
        /// EBP is the character's registration, normally looked up in the inline array.
        constexpr CodeSite Lookup = { { 0x000DBBE8 }, "8D 83 20 23 00 00 8B FF 3B C5 75 0B 8A 8C 1F 60 29" };
        /// Remove the mapping and fixture, clearing both owner pointers.
        constexpr CodeSite Detach = { { 0x000DBC0D }, "8B 45 34 8B 48 0C 56 8B 71 58 8B 0B E8 02 0C FA" };
        /// Only the twenty inline entries have an occupancy flag to clear.
        constexpr CodeSite Clear = { { 0x000DBC52 }, "C6 84 1F 60 29 00 00 00 5F 5D C2 04 00" };
        /// Return from removal.
        constexpr CodeSite Done = { { 0x000DBC5A }, "5F 5D C2 04 00 CC 8B 80 B4 00 00" };
        /// Before solving, the active branch updates the assembly at [ESI] from the owner at [ESI-4].
        constexpr CodeSite Transform = { { 0x000E0B5E }, "8B 46 FC 0F 28 40 70 0F 28 88 80 00 00 00" };
        /// EDI advanced past the last inline entry, ESI and EDI are about to be overwritten.
        constexpr CodeSite Transformed = { { 0x000E0BDE }, "33 FF 8D B3 08 8B 00 00 EB 08 8D A4 24 00 00" };
        /// After solving, the active branch applies the result to the registration in EDI.
        constexpr CodeSite Apply = { { 0x000E0C4B }, "8B C7 E8 4E FD FF FF 46 83 C7 50 83 FE 14 7C E5" };
        /// ESI advanced past the last inline entry.
        constexpr CodeSite Applied = { { 0x000E0C5B }, "8B 0B 33 F6 89 B3 00 8B 00 00 E8 B6 BB F9" };
    }

    bool PartnerPool::InstallPhysics(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Full, Allocate, Find, Attach, Lookup, Detach, Clear, Done, Transform, Transformed, Apply, Applied };
        if (!black::PhysicsSystem::Current || !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "partner collisions", Sites))
            return false;

        hooks.HookInstruction(Full.Address, [this](InstructionContext& cpu)
        {
            const auto stack = GPointer<GPointer<AIBrain>>(cpu.GetRegister(Register::ESP));
            if (Owns(stack[4]))
                cpu.ContinueAt(Allocate.Address);
        });
        hooks.HookInstruction(Find.Address, [this](InstructionContext& cpu)
        {
            const auto frame = GPointer<GPointer<Character>>(cpu.GetRegister(Register::EBP));
            const auto owner = frame[2];
            if (!owner || !Owns(owner->Brain))
                return;
            const auto index = (owner->Brain.GetAddress() - controllers.GetAddress()) / sizeof(AIBrain);
            cpu.GetRegister(Register::ESI) = (colliders + index).GetAddress();
            cpu.ContinueAt(Attach.Address);
        });
        hooks.HookInstruction(Lookup.Address, [this](InstructionContext& cpu)
        {
            auto slot = GPointer<CharacterCollider>(cpu.GetRegister(Register::EBP));
            if (Owns(slot) && slot->Owner)
                cpu.ContinueAt(Detach.Address);
        });
        hooks.HookInstruction(Clear.Address, [this](InstructionContext& cpu)
        {
            if (Owns(GPointer<CharacterCollider>(cpu.GetRegister(Register::EBP))))
                cpu.ContinueAt(Done.Address);
        });

        // Both loops increment their index before testing the limit. Additional
        // iterations enter after the flag check and never read past the native array.
        hooks.HookInstruction(Transformed.Address, [this](InstructionContext& cpu)
        {
            if (auto slot = Next(cpu.GetRegister(Register::EDI)))
            {
                cpu.GetRegister(Register::ESI) = GPointer<void>::Of(&slot->Assembly).GetAddress();
                cpu.ContinueAt(Transform.Address);
            }
        });
        hooks.HookInstruction(Applied.Address, [this](InstructionContext& cpu)
        {
            if (auto slot = Next(cpu.GetRegister(Register::ESI)))
            {
                cpu.GetRegister(Register::EDI) = slot.GetAddress();
                cpu.ContinueAt(Apply.Address);
            }
        });
        return true;
    }

    bool PartnerPool::Owns(foundry::GPointer<black::CharacterCollider> collider) const noexcept
    {
        const auto offset = collider.GetAddress() - colliders.GetAddress();
        return colliders && offset < sizeof(CharacterCollider) * Extra && offset % sizeof(CharacterCollider) == 0;
    }

    GPointer<CharacterCollider> PartnerPool::Next(std::uint32_t& index) const noexcept
    {
        constexpr unsigned Count = std::tuple_size_v<decltype(black::PhysicsSystem::Characters)>;
        if (!original || index < Count)
            return {};
        for (; index < Count + Extra; ++index)
            if (colliders[index - Count].Owner)
                return colliders + (index - Count);
        return {};
    }
}
