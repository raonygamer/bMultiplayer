#include <multiplayer/campaign/Actors.hpp>

#include <foundry/Runner.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

namespace multiplayer::campaign
{
    using black::AIManager;
    using black::Character;
    using black::CharacterPool;
    using foundry::GPointer;

    namespace
    {
        using bjit::guest::Register;
        using bjit::hook::InstructionContext;
        using foundry::game::CodeSite;

        /// 0x1C2F30 and 0x1C30D0 skip squad models 29..31 before testing distance.
        /// The first returns the closest enemy, the second collects up to five grenade warnings.
        constexpr CodeSite Nearest = { { 0x001C2FB3 }, "8D 8A A0 00 00 00 8B 19 89 5C 24 10 8B 59 04 89" };
        /// Advance ESI, preserving the nearest eligible body already in EAX.
        constexpr CodeSite NextNearest = { { 0x001C3023 }, "83 C6 04 4F 0F 85 3C FF FF FF 5F 5E 5B 8B" };
        /// ECX is the next character about to contribute its position to EDX's list.
        constexpr CodeSite Warning = { { 0x001C3168 }, "81 C1 A0 00 00 00 8B 01 89 44 24 10 8B 41 04 89" };
        /// Increment the list index without advancing the output count.
        constexpr CodeSite NextWarning = { { 0x001C31FA }, "8B 87 B4 79 00 00 46 3B F0 0F 8C 07 FF FF FF 5F" };

        /// 0x1D7796 and the per-frame retry at 0x1C1F2B both reach the
        /// allocation here, before the order has been accepted by a brain.
        constexpr CodeSite AllocateTarget = { { 0x001C1EE2 }, "8B 15 ? ? ? ? 53 81 C2 A8 0F 00 00 E8 ? ? ? ? 89 43 30" };
        /// Retain the registration and try attaching the order to the current brain.
        constexpr CodeSite AttachOrder = { { 0x001C1EF7 }, "8B 43 24 8B 80 24 03 00 00 8B 88 A8 1F 00 00 85 C9 75 06 89 98 A8 1F 00 00" };

        /// BLACK's scripted order. The disable path at 0x1D772E returns this one ID.
        struct Order
        {
            foundry::Padding<0x30> State; ///< Script and actor bindings.
            std::uint32_t Target;         ///< Owned index, or UINT32_MAX.
        };

        /// Native target table entry populated by 0x188070.
        struct Target
        {
            std::uint32_t State;  ///< Per-target state.
            std::uint32_t Kind;   ///< Zero for characters, one for scripted orders.
            GPointer<void> Owner; ///< Object that registered this target.
        };

        /// AIManager's target table, separate from its controller and behaviour pools.
        struct Targets
        {
            foundry::Padding<0xFA8> Header; ///< Scheduler and spawn state.
            std::uint32_t Occupied;         ///< One bit per active entry.
            std::array<Target, 32> Entries; ///< Indexed by the order's Target field.
        };

        static_assert(offsetof(Targets, Entries) == 0xFAC && sizeof(Target) == 12);
        static_assert(offsetof(Target, Kind) == 4 && offsetof(Target, Owner) == 8);

        /// 0x1ABCC6 returns early for TargetID == -1, even if the
        /// independent behaviour acquisition at 0x1DF538 succeeded.
        constexpr CodeSite Untargeted = { { 0x001ABCD1 }, "5F 32 C0 5D C2 04 00 56 8D B5 A8 0F 00 00 56 E8 ? ? ? ? 8B CF" };
        /// Normal teardown after forgetting the target (0x1ABD19, ret 4).
        constexpr CodeSite Destroy = { { 0x00189970 }, "55 8B 6C 24 08 8B 85 C4 00 00 00 48 56 57 8B BD 44 03 00 00 74 0F" };
        using ReleaseBehaviour = foundry::GFunction<bool(foundry::InRegister<Register::ECX, GPointer<void>>, GPointer<Character>)>;

        /// Owner on the behaviour and reciprocal character field cleared by 0x1899BF.
        struct Behaviour
        {
            foundry::Padding<0x20> Header; ///< Native lifecycle state.
            GPointer<Character> Owner;     ///< Character currently using this slot.
        };

        struct Binding
        {
            foundry::Padding<0x344> Header; ///< Character before the behaviour pointer.
            GPointer<Behaviour> Slot;       ///< Assigned by 0x189A2C.
        };

        /// The release path also assumes every character acquired a behaviour.
        constexpr CodeSite Release = { { 0x001899B8 }, "8B 15 ? ? ? ? 57 C7 47 20 00 00 00 00 52" };
        /// Return without invoking the destructor on an empty entry.
        constexpr CodeSite Released = { { 0x001899D9 }, "5F 5E B0 01 5D C2 04 00 CC CC CC CC CC CC CC CC CC CC" };
        /// The behaviour allocator has saved ESI and selected the pool for EDI's character.
        constexpr CodeSite Search = { { 0x00189A0C }, "8B 71 08 33 C0 85 F6 7E 0E 8B 51 04 80 3C 02" };
        /// No free index. ECX still points at the beginning of the selected pool.
        constexpr CodeSite Exhausted = { { 0x00189A23 }, "33 C0 8B 15 ? ? ? ? 50 89 87 44 03 00 00 52 89 78 20" };
        /// BLACK stores the slot in the character first, then unconditionally writes its backlink.
        constexpr CodeSite Bind = { { 0x00189A33 }, "89 78 20 E8 ? ? ? ? 83 C4 08 5E B0 01 C3" };
        /// Discard both pending initializer arguments and return through the normal epilogue.
        constexpr CodeSite Bound = { { 0x00189A3B }, "83 C4 08 5E B0 01 C3 C6 04 02 01 8B 09 8B" };
    }

    unsigned Actors::FreeBehaviours(const AIManager& manager)
    {
        if (!manager.Used || !manager.Behaviours || manager.Count > 64)
            return 0;
        unsigned free = 0;
        for (unsigned i = 0; i < manager.Count; ++i)
            free += !manager.Used[i] && manager.Behaviours[i];
        return free;
    }

    bool Actors::InstallPool(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Nearest, NextNearest, Warning, NextWarning, AllocateTarget, AttachOrder, Untargeted, Destroy, Search, Exhausted, Bind, Bound, Release, Released };
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "campaign character pool", Sites))
            return false;

        // A guest drives soldiers from the server, so a brain may never
        // acknowledge a pending order locally. Re-registering every tick
        // overwrites its one ID and eventually strands every target slot.
        hooks.HookInstruction(AllocateTarget.Address, [this](InstructionContext& cpu)
        {
            const auto* ai = active ? AIManager::Get() : nullptr;
            if (!ai)
                return;
            const GPointer<Order> order(cpu.GetRegister(Register::EBX));
            const auto table = GPointer<const AIManager>::Of(ai).As<const Targets>();
            const auto index = order->Target;
            if (index >= table->Entries.size() || !(table->Occupied & (1u << index)))
                return;
            const auto& entry = table->Entries[index];
            if (entry.Kind == 1 && entry.Owner == order.As<void>())
                cpu.ContinueAt(AttachOrder.Address);
        });

        // Scripted orders, distractions and soldiers share only 32 target
        // IDs. A legitimately full table must not leak a behaviour on death.
        hooks.HookInstruction(Untargeted.Address, [this](InstructionContext& cpu)
        {
            const GPointer<AIManager> manager(cpu.GetRegister(Register::EBP));
            const GPointer<Character> body(cpu.GetRegister(Register::EBX));
            if (!active || !manager || manager.Get() != AIManager::Get() || !body || body->Type != 1)
                return;
            const auto slot = body.As<Binding>()->Slot;
            if (!slot || slot->Owner != body)
                return;
            // As at 0x1ABD13, ECX addresses the owner of both behaviour pools.
            const ReleaseBehaviour destroy(Destroy.Address);
            destroy(GPointer<void>(manager.GetAddress() + 0x22C48), body);
        });

        // A squad member may have to use a hostile model. Exclude its script identity
        // at both branch points without mutating a controller shared with other systems.
        hooks.HookInstruction(Nearest.Address, [this](InstructionContext& cpu)
        {
            if (active && IsPartner(GPointer<Character>(cpu.GetRegister(Register::EDX))->Object.Key))
                cpu.ContinueAt(NextNearest.Address);
        });
        hooks.HookInstruction(Warning.Address, [this](InstructionContext& cpu)
        {
            if (active && IsPartner(GPointer<Character>(cpu.GetRegister(Register::ECX))->Object.Key))
                cpu.ContinueAt(NextWarning.Address);
        });
        hooks.HookFunction(CharacterPool::MakeRoom, [this](auto& original, GPointer<CharacterPool> pool)
        {
            const auto* manager = active ? AIManager::Get() : nullptr;
            if (!pool || !manager || spawning)
                return original(pool);
            const bool extended = reserve.Extended(*pool);
            if ((!manager->Free || pool->Count >= pool->Capacity || !FreeBehaviours(*manager)) && !YieldReinforcement(*pool))
                YieldPartner(*pool);
            // When the mission itself is full, let BLACK retire a mission character
            // by the usual distance rule. Partners occupy the tail of this table.
            const auto makeRoom = [&]()
            {
                if (!extended || pool->Count < manager->Brains.size() || manager->Free)
                    return original(pool);
                const auto capacity = pool->Capacity;
                const auto tail = pool->Count - manager->Brains.size();
                pool->Capacity = pool->Count = manager->Brains.size();
                const bool result = original(pool);
                pool->Count += tail;
                pool->Capacity = capacity;
                return result;
            };
            if (!makeRoom())
                return false;
            return manager->Free && FreeBehaviours(*manager) != 0;
        });
        // A scripted character can acquire a behaviour without the usual room check.
        // Retry only if a verified partner yielded an actual AI slot.
        hooks.HookInstruction(Exhausted.Address, [this](InstructionContext& cpu)
        {
            auto* manager = active ? AIManager::Get() : nullptr;
            if (!manager || cpu.GetRegister(Register::ECX) != GPointer<void>::Of(&manager->Behaviours).GetAddress())
                return;
            auto* pool = CharacterPool::Get();
            const auto* incoming = GPointer<Character>(cpu.GetRegister(Register::EDI)).Get();
            if (pool && (YieldReinforcement(*pool, incoming) || YieldPartner(*pool, incoming)) && FreeBehaviours(*manager))
                cpu.ContinueAt(Search.Address);
        });
        hooks.HookInstruction(Release.Address, [this](InstructionContext& cpu)
        {
            if (active && !cpu.GetRegister(Register::EDI))
                cpu.ContinueAt(Released.Address);
        });
        hooks.HookInstruction(Bind.Address, [this](InstructionContext& cpu)
        {
            if (active && !cpu.GetRegister(Register::EAX))
                cpu.ContinueAt(Bound.Address);
        });
        return true;
    }
}
