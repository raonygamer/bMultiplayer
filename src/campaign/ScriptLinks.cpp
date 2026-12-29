#include <multiplayer/campaign/Scenery.hpp>

#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/AreaTrigger.hpp>
#include <foundry/black/ScriptObject.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <span>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        using bjit::guest::Register;
        using foundry::game::CodeSite;

        /// USA 0x1B48C4 has resolved the current output into ECX. No argument
        /// has been pushed. The next iteration continues safely at 0x1B48CA.
        constexpr CodeSite Dispatch = { { 0x001B48C4 }, "8B 11 53 FF 52 08 0F B6 47 14 46 3B F0 7C E3" };
        constexpr CodeSite Advance = { { 0x001B48CA }, "0F B6 47 14 46 3B F0 7C E3 5B 5E 5F C2 04 00" };
        /// 0x1DAF5A passes the unit's embedded script lists to this constructor.
        constexpr CodeSite Construct = { { 0x001D77A0 }, "83 EC 10 53 33 DB 55 8B 6C 24 1C 56 8B 74 24 24" };
        /// One-shot explosions are live effects. Their persistent results arrive
        /// through the damage journal and the physical registration snapshots.
        constexpr CodeSite Explosion = { { 0x001E1790 }, "51 56 8B F1 8B 46 20 F3 0F 10 40 44 0F 2F 05 ? ? ? ?" };

        using List = GPointer<GPointer<ScriptObject>>;

        /// Resident lists built at 0x1D7AF2..0x1D888B. Lists are addressed
        /// within a unit. Allocation addresses and vtables never cross the wire.
        struct ScriptTables
        {
            foundry::Padding<0x40> Header;   ///< UnitSlot before the script block.
            List First;                      ///< First list at 0x1D7C99.
            unsigned FirstCount;             ///< Count at 0x1D7C96.
            List Areas;                      ///< AreaTrigger list at 0x1D7B3E.
            unsigned AreaCount;              ///< Area count.
            std::array<List, 16> Tables;     ///< Timers, gates, counters, effects and spawns.
            std::array<unsigned, 17> Counts; ///< Separate list lengths in native order.

            /// @param list Stable logical list, excluding the duplicate order index.
            /// @return Entries owned by this unit only.
            std::span<const GPointer<ScriptObject>> Get(unsigned list) const
            {
                if (list >= 17)
                    return {};
                // The auxiliary order table (+0x28) and its cursor (+0x78)
                // are allocated separately, as is the count at +0x80.
                constexpr std::array Table = { 0, 1, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
                constexpr std::array Count = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 11, 13, 14, 15, 16 };
                const auto entries = list == 0 ? First : list == 1 ? Areas
                                                                   : Tables[Table[list - 2]];
                const auto size = list == 0 ? FirstCount : list == 1 ? AreaCount
                                                                     : Counts[Count[list - 2]];
                if (!entries || size > 65535)
                    return {};
                return { entries.Get(), size };
            }
        };

        static_assert(offsetof(ScriptTables, Areas) == offsetof(UnitSlot, Triggers));
        static_assert(offsetof(ScriptTables, Tables) == 0x50 && offsetof(ScriptTables, Counts) == 0x90);

        /// @param slot Resident mission unit.
        /// @return Its script tables for the duration of the dispatch.
        const ScriptTables& Scripts(const UnitSlot& slot)
        {
            return *GPointer<const UnitSlot>::Of(&slot).As<const ScriptTables>();
        }

        /// @param object Authored target of this link.
        /// @return Whether activation belongs to the campaign and can be identified after streaming.
        bool Shared(const ScriptObject& object)
        {
            const auto* methods = object.Methods.Get();
            // Visibility belongs to the view in each process.
            return object.ID() && methods && methods != SceneAction::Type31.Get() && methods != SceneAction::Type32.Get() &&
                   methods->Trigger.GetAddress();
        }
    }

    bool Scenery::InstallLinks(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Dispatch, Advance, Construct, Explosion };
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "mission links", Sites))
            return false;
        hooks.HookInstruction(Dispatch.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (!owner)
                return;
            const auto* world = World::Get();
            const auto room = network.GetRoom();
            if (!world || world->Transition || world->LoadState != UnitSlot::Ready || room.Local >= Capacity)
                return;
            const GPointer<ScriptObject> target(cpu.GetRegister(Register::ECX));
            if (!target || !Shared(*target))
                return;
            for (const auto& slot : world->Slots)
            {
                if (slot.State != UnitSlot::Ready || !slot.Active || slot.Resident < 1 || slot.Resident > 255)
                    continue;
                const auto& scripts = Scripts(slot);
                for (std::uint8_t i = 0; i < 17; ++i)
                {
                    const auto entries = scripts.Get(i);
                    const auto it = std::ranges::find(entries, target);
                    if (it == entries.end())
                        continue;
                    if (room.Mode == Role::Guest || applying)
                    {
                        // Nested links are individual server decisions too. Never
                        // dispatch them a second time from a local timer or kill.
                        cpu.ContinueAt(Advance.Address);
                    }
                    else if (room.Mode == Role::Host)
                    {
                        const bool transient = target->Methods->Trigger.GetAddress() == Explosion.Address;
                        Remember({ .ID = target->ID(), .After = 0, .Before = 0, .Part = 0, .Unit = static_cast<std::uint8_t>(slot.Resident), .Index = static_cast<std::uint16_t>(it - entries.begin()), .List = i, .Instigated = cpu.GetRegister(Register::EBX) != 0, .Transient = transient });
#if defined(MULTIPLAYER_SCENARIOS)
                        foundry::Logger::Info("multiplayer: sent link {:x} table {} index {} {}", target->ID(), i, it - entries.begin(), transient ? "burst" : "persistent");
#endif
                    }
                    return;
                }
            }
        });
        return true;
    }

    bool Scenery::Fire(const Change& change, const UnitSlot& slot, World& world, bool quiet)
    {
        const auto entries = Scripts(slot).Get(change.List);
        if (change.Index >= entries.size())
            return false;
        const auto target = entries[change.Index];
        if (!target || target->ID() != change.ID || !Shared(*target))
            return false;
        if (quiet && target->Methods->Trigger.GetAddress() == Explosion.Address)
            return true;
#if defined(MULTIPLAYER_SCENARIOS)
        foundry::Logger::Info("multiplayer: received link {:x} table {} index {} {}", change.ID, change.List, change.Index, target->Methods->Trigger.GetAddress() == Explosion.Address ? "burst" : "persistent");
#endif
        const auto actor = change.Instigated ? GPointer<Character>::Of(&world.Local).As<void>() : nullptr;
        target->Methods->Trigger(target, actor);
        return true;
    }
}
