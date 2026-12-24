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

        /// @tparam Prop Kind of placed object.
        /// @param object Entry of a resident unit pool.
        /// @return Persistent identity even after destruction clears the live key.
        std::uint64_t Name(const UnitProp& object)
        {
            if (const auto placement = object.Placement)
                return (static_cast<std::uint64_t>(placement->Keys[3]) << 32) | placement->Keys[2];
            return std::bit_cast<std::uint64_t>(object.Key);
        }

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
        history.clear();
        seen.clear();
        cursors = {};
        replay = 0;
    }

    void Scenery::Capture(const UnitProp& object, unsigned part, int before, bool destroy)
    {
        const auto* world = World::Get();
        if (!world || before < 0 || before >= 255 || world->LoadState != UnitSlot::Ready)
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
            const auto next = destroy ? -1 : model->Parts[before].Next;
            if (next < -1 || next >= model->StateCount || before == next)
                return;
            Remember({ Name(object), static_cast<std::int16_t>(next), static_cast<std::uint8_t>(before), static_cast<std::uint8_t>(part), static_cast<std::uint8_t>(slot.Resident), false });
            return;
        }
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
        if ((data[20] != 3 && data[20] != 4) || (data[20] == 3) != (data[7] == Compact) || data[21] != 1)
            return;
        const Change change{ event.ID(), protocol::Read<std::int16_t>(data, 18), data[22], data[7], data[23], true };
        if (!change.ID || !change.Unit || !world.Definition || change.Unit > world.Definition->UnitCount || change.After < -1 || change.After > 254 ||
            change.Before == 255 || change.Before == change.After || seen.contains({ change.ID, change.Unit, change.Before }))
            return;
        const bool guest = network.GetRoom().Mode == Role::Guest;
        applying = guest;
        const bool changed = Apply(change, world, guest && data[24]);
        applying = false;
        // Host decisions can precede activation of the recipient's next unit.
        // Guest requests must prove their transition against a live host model.
        if (guest || changed)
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
            if (!change.Received || slot)
            {
                Event event(Operation::Prop);
                event.Data[7] = change.Part;
                protocol::Write(event.Data, 10, change.ID);
                protocol::Write(event.Data, 18, change.After);
                event.Data[20] = change.Part == Compact ? 3 : 4;
                event.Data[22] = change.Before;
                event.Data[23] = change.Unit;
                event.Data[24] = cursor.Index < cursor.Baseline;
                if (!events.SendProp(slot, event))
                    return;
                --budget;
            }
            ++cursor.Index;
        }
    }

    void Scenery::Update(const Player& local, World& world)
    {
        if (!owner)
            return;
        const auto room = network.GetRoom();
        if (room.Mode == Role::Guest)
            Flush(0, local);
        else
            for (std::uint8_t slot = 1; slot < Capacity; ++slot)
                if (room.Members & (1 << slot))
                    Flush(slot, local);

        const auto end = std::min(history.size(), replay + 24);
        applying = true;
        while (replay < end)
            Apply(history[replay++], world, true);
        applying = false;
    }
}
