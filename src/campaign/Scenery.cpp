#include <multiplayer/campaign/Scenery.hpp>

#include "Placements.hpp"

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;
    using namespace placements;

    namespace
    {
        constexpr std::uint8_t Compact = 255; ///< Sentinel in BKCO's part field.
        constexpr std::size_t Limit = 32768;  ///< Bound per mission, including inactive units.

    }

    Scenery::Scenery(API& service, Events& channel) :
        network(service),
        events(channel)
    {
    }

    bool Scenery::Install(foundry::HookGroup& hooks)
    {
        if (!CompactProp::Change || !CompoundProp::Change || !CompactProp::Damage || !CompoundProp::Damage || !UnitSlot::Activate ||
            !InstallMotion(hooks) || !InstallLinks(hooks))
            return false;
        hooks.HookFunction(CompactProp::Damage, [this](auto& original, GPointer<CompactProp> prop, float amount)
        {
            if (prop && IsReplica(prop->Object, true))
                return;
            const float initial = prop ? prop->Health : 0;
            const int state = prop ? prop->State : -1;
            original(prop, amount);
            if (owner && !applying && prop && state == prop->State && prop->Health < initial)
                Capture(prop->Object, Compact, state, state, prop->Health);
        });
        hooks.HookFunction(CompoundProp::Damage, [this](auto& original, GPointer<CompoundProp> prop, unsigned part, float amount, unsigned flags)
        {
            if (prop && IsReplica(prop->Object, false))
                return;
            if (!prop || !prop->Parts || part >= prop->Count)
                return;
            const auto initial = prop->Parts[part];
            original(prop, part, amount, flags);
            if (owner && !applying && prop->Parts && part < prop->Count && initial.State == prop->Parts[part].State &&
                prop->Parts[part].Health < initial.Health)
                Capture(prop->Object, part, initial.State, initial.State, prop->Parts[part].Health);
        });
        hooks.HookFunction(CompactProp::Change, [this](auto& original, GPointer<CompactProp> prop, unsigned destroy, unsigned flags)
        {
            const int before = prop ? prop->State : -1;
            original(prop, destroy, flags);
            if (owner && !applying && prop && before != prop->State)
                Capture(prop->Object, Compact, before, prop->State);
        });
        hooks.HookFunction(CompoundProp::Change, [this](auto& original, GPointer<CompoundProp> prop, unsigned part, unsigned destroy)
        {
            const int before = prop && prop->Parts && part < prop->Count ? prop->Parts[part].State : -1;
            if (owner && !applying && before >= 0 && network.GetRoom().Mode == Role::Host)
                if (const auto* world = World::Get())
                    for (const auto& slot : world->Slots)
                        if (slot.State == UnitSlot::Ready && slot.Active && slot.Resident > 0 && slot.Resident <= 255 && Index(prop->Object, slot.Compound, slot.CompoundCount) >= 0)
                            Observe(*prop, static_cast<std::uint8_t>(slot.Resident));
            original(prop, part, destroy);
            if (owner && !applying && before >= 0)
            {
                const int after = prop->Parts && part < prop->Count ? prop->Parts[part].State : -1;
                if (before != after)
                    Capture(prop->Object, part, before, after);
            }
        });
        hooks.HookFunction(UnitSlot::Activate, [this](auto& original, GPointer<UnitSlot> slot)
        {
            original(slot);
            if (owner && slot && slot->Active)
            {
                // The neighbouring unit can still be running. Replaying its links
                // here would restart timers and fire already consumed triggers.
                std::erase_if(deferred, [&](const Deferred& entry)
                {
                    return history[entry.Index].Unit == slot->Resident;
                });
                for (std::size_t i = 0; i < history.size(); ++i)
                    if (history[i].Unit == slot->Resident && !history[i].Transient)
                        deferred.push_back({ i, true });
                for (auto& [key, body] : bodies)
                    if (key.Unit == slot->Resident)
                    {
                        body.Restore = true;
                        body.Blending = false;
                        body.Received = 0;
                        body.Attempts = 0;
                        body.Next = 0;
                    }
            }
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
        bodies.clear();
        for (auto& queue : motion)
            queue.clear();
        nextSample = 0;
        deferred.clear();
        seen.clear();
        cursors = {};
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
            if (compact ? Index(object, slot.Compact, slot.CompactCount) >= 0 : Index(object, slot.Compound, slot.CompoundCount) >= 0)
                return true;
        }
        return false;
    }

    void Scenery::Capture(const UnitProp& object, unsigned part, int before, int after, float health)
    {
        const auto* world = World::Get();
        if (network.GetRoom().Mode != Role::Host || !world || before < 0 || before >= 255 || world->LoadState != UnitSlot::Ready)
            return;
        for (const auto& slot : world->Slots)
        {
            if (slot.State != UnitSlot::Ready || !slot.Active || slot.Resident < 1 || slot.Resident > 255)
                continue;
            const bool placed = part == Compact ? Index(object, slot.Compact, slot.CompactCount) >= 0 : Index(object, slot.Compound, slot.CompoundCount) >= 0;
            if (!placed)
                continue;
            const auto model = object.Model.As<PropModel>();
            if (!model || !model->Parts || before >= model->StateCount)
                return;
            if (after < -1 || after >= model->StateCount || !(health >= 0 && std::isfinite(health)))
                return;
            if (after != before && after != model->Parts[before].Next)
                after = -1;
            Remember({ Name(object), static_cast<std::int16_t>(after), static_cast<std::uint8_t>(before), static_cast<std::uint8_t>(part), static_cast<std::uint8_t>(slot.Resident), health });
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

    bool Scenery::Remember(Change change)
    {
        if (!change.ID || history.size() >= Limit)
            return false;
        if (change.List == 255 && change.Before != change.After && !seen.emplace(change.ID, change.Unit, change.Before).second)
            return false;
        if (change.List == 255 && change.Part == Compact && change.After < 0)
        {
            // Retire every fixture of the destroyed object before a late join
            // or unit reload can resubmit its last pose. Compound siblings live on.
            auto it = bodies.lower_bound({ change.ID, change.Unit, 0, false });
            while (it != bodies.end() && it->first.ID == change.ID && it->first.Unit == change.Unit)
            {
                if (!it->first.Compound)
                    it = bodies.erase(it);
                else
                    ++it;
            }
        }
        history.push_back(change);
        return true;
    }

    void Scenery::ReceiveChange(const Change& change, World& world, bool quiet)
    {
        if (!Remember(change))
            return;
        const auto index = history.size() - 1;
        if (!deferred.empty())
        {
            deferred.push_back({ index, quiet });
            return;
        }
        applying = true;
        const bool applied = Apply(change, world, quiet);
        applying = false;
        // The unit can be activating this tick. Inactive units also restore
        // from history when BLACK later makes their scripts resident.
        if (!applied && change.List == 255)
            deferred.push_back({ index, true });
    }

    bool Scenery::Apply(const Change& change, World& world, bool quiet)
    {
        const auto slot = std::ranges::find_if(world.Slots, [&](const UnitSlot& unit)
        {
            return unit.Active && unit.State == UnitSlot::Ready && unit.Resident == change.Unit;
        });
        if (slot == world.Slots.end())
            return false;
        if (change.List != 255)
            return Fire(change, *slot, world, quiet);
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
        if (change.After != change.Before && change.After != -1 && change.After != definition.Next)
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
        // Some assets cross thresholds for smoke, movement or animation without changing model.
        // Only reproduce the difference, so a delayed record cannot heal a part or fire it twice.
        if (change.After == change.Before)
        {
            if (!std::isfinite(health) || health <= change.Health)
                return true;
            if (compact)
                CompactProp::Damage(single, health - change.Health);
            else
                CompoundProp::Damage(multiple, part, health - change.Health, 0);
            return state() != change.Before || (compact ? single->Health : multiple->Parts[part].Health) <= change.Health;
        }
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

    void Scenery::Receive(const Event& event, World& world, std::uint64_t now)
    {
        const auto& data = event.Data;
        if (event.Type() == Operation::Motion)
        {
            ReceiveMotion(event, now);
            return;
        }
        if (event.Type() == Operation::Script)
        {
            if (network.GetRoom().Mode != Role::Guest || event.Actor() || !event.ID() || !data[7] || !world.Definition ||
                data[7] > world.Definition->UnitCount || data[20] >= 17 || data[21] != 1 || data[22] > 1 || data[23] > 1)
                return;
            const Change link{ .ID = event.ID(), .After = 0, .Before = 0, .Part = 0, .Unit = data[7], .Index = protocol::Read<std::uint16_t>(data, 18), .List = data[20], .Instigated = data[22] != 0 };
            ReceiveChange(link, world, data[23] != 0);
            return;
        }
        if (network.GetRoom().Mode != Role::Guest || event.Actor() || data[24] > 1 || (data[20] != 3 && data[20] != 4) || (data[20] == 3) != (data[7] == Compact) || data[21] != 1)
            return;
        const Change change{ event.ID(), protocol::Read<std::int16_t>(data, 18), data[22], data[7], data[23], protocol::Read<float>(data, 26) };
        if (!change.ID || !change.Unit || !world.Definition || change.Unit > world.Definition->UnitCount || change.After < -1 || change.After > 254 ||
            change.Before == 255 || !(change.Health >= 0 && std::isfinite(change.Health)) || seen.contains({ change.ID, change.Unit, change.Before }))
            return;
        ReceiveChange(change, world, data[24] != 0);
    }

    void Scenery::Flush(std::uint8_t slot, const Player& local)
    {
        auto& cursor = cursors[slot];
        const auto* target = network.GetPlayer(slot);
        if (!target || !target->Ready || target->Level != local.Level || target->Joining)
            return;
        const auto id = network.GetParticipant(slot);
        if (id != cursor.Participant || target->Load != cursor.Load)
        {
            cursor = { 0, history.size(), id, target->Load };
            motion[slot].clear();
            for (auto& [key, body] : bodies)
                if (body.Sample.Valid())
                {
                    body.Dirty.set(slot);
                    motion[slot].push_back(key);
                }
        }
        unsigned budget = 6;
        while (budget && cursor.Index < history.size())
        {
            const auto& change = history[cursor.Index];
            if (change.List != 255)
            {
                const bool quiet = cursor.Index < cursor.Baseline;
                if (!quiet || !change.Transient)
                {
                    Event event(Operation::Script);
                    event.Data[7] = change.Unit;
                    protocol::Write(event.Data, 10, change.ID);
                    protocol::Write(event.Data, 18, change.Index);
                    event.Data[20] = change.List;
                    event.Data[22] = change.Instigated;
                    event.Data[23] = quiet;
                    if (!events.SendTo(slot, event))
                        return;
                    --budget;
                }
                ++cursor.Index;
                continue;
            }
            Event event(Operation::Prop);
            event.Data[7] = change.Part;
            protocol::Write(event.Data, 10, change.ID);
            protocol::Write(event.Data, 18, change.After);
            event.Data[20] = change.Part == Compact ? 3 : 4;
            event.Data[22] = change.Before;
            event.Data[23] = change.Unit;
            event.Data[24] = cursor.Index < cursor.Baseline;
            protocol::Write(event.Data, 26, change.Health);
            if (!events.SendTo(slot, event))
                return;
            --budget;
            ++cursor.Index;
        }
        if (cursor.Index == history.size())
            SendMotion(slot);
    }

    void Scenery::Update(const Player& local, World& world, std::uint64_t now)
    {
        if (!owner)
            return;
        const auto room = network.GetRoom();
        Simulate(world, now);
        if (room.Mode == Role::Host)
        {
            Reconcile(world);
            for (std::uint8_t slot = 1; slot < Capacity; ++slot)
                if (room.Members & (1 << slot))
                    Flush(slot, local);
        }

        applying = true;
        for (unsigned i = 0; i < 24 && !deferred.empty(); ++i)
        {
            const auto entry = deferred.front();
            deferred.pop_front();
            Apply(history[entry.Index], world, entry.Quiet);
        }
        applying = false;
    }
}
