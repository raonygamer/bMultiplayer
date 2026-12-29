#include <multiplayer/campaign/Scenery.hpp>

#include <algorithm>
#include <bit>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        constexpr std::uint8_t Compact = 255; ///< Sentinel in BKCO's part field.
        constexpr std::size_t Limit = 32768;  ///< Bound per mission, including inactive units.

        /// @param object Entry of a resident unit pool.
        /// @return Persistent identity even after destruction clears the live key.
        std::uint64_t Name(const UnitProp& object)
        {
            if (const auto placement = object.Placement)
                return (static_cast<std::uint64_t>(placement->Keys[3]) << 32) | placement->Keys[2];
            return std::bit_cast<std::uint64_t>(object.Key);
        }

        /// @tparam Prop Kind of placed object.
        /// @param object Candidate placement.
        /// @param pool Resident array start.
        /// @param count Entries in the resident array.
        /// @return True only for a unit placement, excluding debris and temporary physics objects.
        template <typename Prop>
        bool Contains(const UnitProp& object, GPointer<Prop> pool, int count)
        {
            if (!pool || count <= 0)
                return false;
            const auto offset = GPointer<const UnitProp>::Of(&object).GetAddress() - pool.GetAddress();
            return offset % sizeof(Prop) == 0 && offset / sizeof(Prop) < static_cast<std::size_t>(count);
        }

        /// @tparam Prop Kind of placed object.
        /// @param pool Resident array start.
        /// @param count Entries in the resident array.
        /// @param id Stable placement key.
        /// @return A live title pointer only for the duration of this operation.
        template <typename Prop>
        GPointer<Prop> Find(GPointer<Prop> pool, int count, std::uint64_t id)
        {
            for (int i = 0; pool && i < count; ++i)
                if (Name(pool[i].Object) == id)
                    return GPointer<Prop>::Of(&pool[i]);
            return {};
        }
    }

    Scenery::Scenery(API& service, Events& channel) :
        network(service),
        events(channel)
    {
    }

    bool Scenery::Install(foundry::HookGroup& hooks)
    {
        if (!CompactProp::Change || !CompoundProp::Change || !CompactProp::Damage || !CompoundProp::Damage || !UnitSlot::Activate)
            return false;
        hooks.HookFunction(CompactProp::Damage, [this](auto& original, GPointer<CompactProp> prop, float amount)
        {
            if (!prop || !IsReplica(prop->Object, true))
                original(prop, amount);
        });
        hooks.HookFunction(CompoundProp::Damage, [this](auto& original, GPointer<CompoundProp> prop, unsigned part, float amount, unsigned flags)
        {
            if (!prop || !IsReplica(prop->Object, false))
                original(prop, part, amount, flags);
        });
        hooks.HookFunction(CompactProp::Change, [this](auto& original, GPointer<CompactProp> prop, unsigned destroy, unsigned flags)
        {
            if (owner && !applying && prop)
                Capture(prop->Object, Compact, prop->State, destroy & 255);
            original(prop, destroy, flags);
        });
        hooks.HookFunction(CompoundProp::Change, [this](auto& original, GPointer<CompoundProp> prop, unsigned part, unsigned destroy)
        {
            if (owner && !applying && prop && prop->Parts && part < prop->Count)
                Capture(prop->Object, part, prop->Parts[part].State, destroy & 255);
            original(prop, part, destroy);
        });
        hooks.HookFunction(UnitSlot::Activate, [this](auto& original, GPointer<UnitSlot> slot)
        {
            original(slot);
            if (owner && slot && slot->Active)
                replay = 0;
        });
        return true;
    }

    void Scenery::Prepare(const Player& local)
    {
        const auto session = network.GetParticipant(0);
        if (session == owner && local.Load == load)
            return;
        owner = session;
        load = local.Load;
        pending.clear();
        history.clear();
        seen.clear();
        cursors = {};
        replay = 0;
    }

    bool Scenery::IsReplica(const UnitProp& object, bool compact) const noexcept
    {
        if (!owner || applying || network.GetRoom().Mode != Role::Guest)
            return false;
        const auto* world = World::Get();
        if (!world || world->LoadState != UnitSlot::Ready)
            return false;
        // Debris and transient effects remain local. Only persistent resident
        // placements can be replayed by the server after a streaming swap.
        for (const auto& slot : world->Slots)
        {
            if (!slot.Active || slot.State != UnitSlot::Ready)
                continue;
            if (compact ? Contains(object, slot.Compact, slot.CompactCount) : Contains(object, slot.Compound, slot.CompoundCount))
                return true;
        }
        return false;
    }

    void Scenery::Capture(const UnitProp& object, unsigned part, int before, bool destroy)
    {
        const auto* world = World::Get();
        if (network.GetRoom().Mode != Role::Host || !world || before < 0 || before >= 255 || world->LoadState != UnitSlot::Ready)
            return;
        for (const auto& slot : world->Slots)
        {
            if (slot.State != UnitSlot::Ready || !slot.Active || slot.Resident < 1 || slot.Resident > 255)
                continue;
            const bool placed = part == Compact ? Contains(object, slot.Compact, slot.CompactCount) : Contains(object, slot.Compound, slot.CompoundCount);
            if (!placed)
                continue;
            const auto model = object.Model.As<PropModel>();
            if (!model || !model->Parts || before >= model->StateCount)
                return;
            if (part != Compact)
            {
                const auto offset = GPointer<const UnitProp>::Of(&object).GetAddress() - slot.Compound.GetAddress();
                Observe(slot.Compound[offset / sizeof(CompoundProp)], static_cast<std::uint8_t>(slot.Resident));
            }
            const auto next = destroy ? -1 : model->Parts[before].Next;
            if (next < -1 || next >= model->StateCount || before == next)
                return;
            Remember({ Name(object), static_cast<std::int16_t>(next), static_cast<std::uint8_t>(before), static_cast<std::uint8_t>(part), static_cast<std::uint8_t>(slot.Resident) });
            return;
        }
    }

    void Scenery::Observe(const CompoundProp& prop, std::uint8_t unit)
    {
        const auto id = Name(prop.Object);
        if (!id || !prop.Parts)
            return;
        auto found = std::ranges::find_if(pending, [=](const Pending& prior)
        {
            return prior.ID == id && prior.Unit == unit;
        });
        auto& watch = found == pending.end() ? pending.emplace_back(Pending{ id, unit }) : *found;
        watch.Age = 0;
        for (unsigned i = 0; i < prop.Count; ++i)
        {
            const auto state = static_cast<unsigned>(prop.Parts[i].State);
            if (state < watch.States.size())
                watch.States.set(state);
        }
    }

    void Scenery::Reconcile(World& world)
    {
        std::erase_if(pending, [&](Pending& watch)
        {
            const auto slot = std::ranges::find_if(world.Slots, [&](const UnitSlot& buffer)
            {
                return buffer.Active && buffer.State == UnitSlot::Ready && buffer.Resident == watch.Unit;
            });
            if (slot == world.Slots.end())
                return true;
            const auto object = Find(slot->Compound, slot->CompoundCount, watch.ID);
            if (!object || (!object->Parts && object->Count))
                return true;
            std::bitset<255> current;
            for (unsigned i = 0; i < object->Count; ++i)
            {
                const auto state = static_cast<unsigned>(object->Parts[i].State);
                if (state < current.size())
                    current.set(state);
            }
            const auto retired = watch.States & ~current;
            if (retired.any())
                for (unsigned i = 0; i < retired.size(); ++i)
                    if (retired[i])
                        // A normal transition already has an entry for this old state.
                        // Apply locates surviving components by state after native compaction.
                        Remember({ watch.ID, -1, static_cast<std::uint8_t>(i), 0, watch.Unit });
            watch.States = current;
            return ++watch.Age >= 3;
        });
    }

    void Scenery::Remember(Change change)
    {
        if (!change.ID || history.size() >= Limit || !seen.emplace(change.ID, change.Unit, change.Before).second)
            return;
        if (replay == history.size())
            ++replay;
        history.push_back(change);
    }

    bool Scenery::Apply(const Change& change, World& world, bool quiet)
    {
        const auto slot = std::ranges::find_if(world.Slots, [&](const UnitSlot& unit)
        {
            return unit.Active && unit.State == UnitSlot::Ready && unit.Resident == change.Unit;
        });
        if (slot == world.Slots.end())
            return false;
        const bool compact = change.Part == Compact;
        GPointer<CompactProp> single;
        GPointer<CompoundProp> multiple;
        unsigned part = change.Part;
        if (compact)
        {
            single = Find(slot->Compact, slot->CompactCount, change.ID);
            if (!single)
                return false;
        }
        else
        {
            multiple = Find(slot->Compound, slot->CompoundCount, change.ID);
            if (!multiple || !multiple->Parts)
                return false;
            // BLACK compacts the component table on destruction. A preceding
            // break can move this state out of the sender's original slot.
            if (part >= multiple->Count || multiple->Parts[part].State != change.Before)
            {
                part = 0;
                while (part < multiple->Count && multiple->Parts[part].State != change.Before)
                    ++part;
                if (part == multiple->Count)
                    return false;
            }
        }
        const auto model = (compact ? single->Object : multiple->Object).Model.As<PropModel>();
        if (!model || !model->Parts || change.Before >= model->StateCount || change.After < -1 || change.After >= model->StateCount)
            return false;
        const auto& definition = model->Parts[change.Before];
        if (change.After != -1 && change.After != definition.Next)
            return false;
        const auto state = [&]() -> int
        {
            if (compact)
                return single->State;
            if (!multiple->Parts || part >= multiple->Count)
                return -1;
            return multiple->Parts[part].State;
        };
        if (state() != change.Before)
            return false;

        const float health = compact ? single->Health : multiple->Parts[part].Health;
        if (!quiet && (definition.Flags & 3) && definition.Next == change.After && std::isfinite(health))
        {
            const float amount = std::max(health, 0.f) + 1;
            if (compact)
                CompactProp::Damage(single, amount);
            else
                CompoundProp::Damage(multiple, part, amount, 0);
        }
        if (state() == change.Before)
        {
            if (compact)
                CompactProp::Change(single, change.After < 0, 0);
            else
                CompoundProp::Change(multiple, part, change.After < 0);
        }
        return state() != change.Before;
    }

    void Scenery::Receive(const Event& event, World& world)
    {
        const auto& data = event.Data;
        if (network.GetRoom().Mode != Role::Guest || event.Actor() || data[24] > 1 || (data[20] != 3 && data[20] != 4) || (data[20] == 3) != (data[7] == Compact) || data[21] != 1)
            return;
        const Change change{ event.ID(), protocol::Read<std::int16_t>(data, 18), data[22], data[7], data[23] };
        if (!change.ID || !change.Unit || !world.Definition || change.Unit > world.Definition->UnitCount || change.After < -1 || change.After > 254 ||
            change.Before == 255 || change.Before == change.After || seen.contains({ change.ID, change.Unit, change.Before }))
            return;
        // The decision may arrive before the recipient activates the target unit.
        applying = true;
        Apply(change, world, data[24] != 0);
        applying = false;
        Remember(change);
    }

    void Scenery::Flush(std::uint8_t slot, const Player& local)
    {
        auto& cursor = cursors[slot];
        const auto* target = network.GetPlayer(slot);
        if (!target || !target->Ready || target->Level != local.Level || target->Joining)
            return;
        const auto id = network.GetParticipant(slot);
        if (id != cursor.Participant || target->Load != cursor.Load)
            cursor = { 0, history.size(), id, target->Load };
        unsigned budget = 6;
        while (budget && cursor.Index < history.size())
        {
            const auto& change = history[cursor.Index];
            Event event(Operation::Prop);
            event.Data[7] = change.Part;
            protocol::Write(event.Data, 10, change.ID);
            protocol::Write(event.Data, 18, change.After);
            event.Data[20] = change.Part == Compact ? 3 : 4;
            event.Data[22] = change.Before;
            event.Data[23] = change.Unit;
            event.Data[24] = cursor.Index < cursor.Baseline;
            if (!events.SendTo(slot, event))
                return;
            --budget;
            ++cursor.Index;
        }
    }

    void Scenery::Update(const Player& local, World& world)
    {
        if (!owner)
            return;
        const auto room = network.GetRoom();
        if (room.Mode == Role::Host)
        {
            Reconcile(world);
            for (std::uint8_t slot = 1; slot < Capacity; ++slot)
                if (room.Members & (1 << slot))
                    Flush(slot, local);
        }

        const auto end = std::min(history.size(), replay + 24);
        applying = true;
        while (replay < end)
            Apply(history[replay++], world, true);
        applying = false;
    }
}
