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
        constexpr std::array Sites = { Nearest, NextNearest, Warning, NextWarning, Search, Exhausted, Bind, Bound, Release, Released };
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "campaign character pool", Sites))
            return false;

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
            if ((!manager->Free || pool->Count >= pool->Capacity || !FreeBehaviours(*manager)) && !YieldReinforcement(*pool) &&
                (!extended || !FreeBehaviours(*manager)))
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
