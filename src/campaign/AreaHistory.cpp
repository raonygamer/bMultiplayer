#include <multiplayer/campaign/AreaHistory.hpp>

#include <foundry/Logger.hpp>
#include <foundry/black/PropAction.hpp>
#include <foundry/black/UnitProp.hpp>
#include <foundry/fixes/Passages.hpp>

#include <algorithm>
#include <array>

namespace multiplayer::campaign
{
    using namespace black;
    using protocol::AreaSequence;

    AreaHistory::AreaHistory(API& service) noexcept :
        network(service)
    {
    }

    bool AreaHistory::Install(foundry::HookGroup& hooks)
    {
        // The guest may enter local visibility and streaming volumes. Shared links
        // fire only when they appear in the server's ordered area history.
        if (!AreaTrigger::Methods || !ScriptObject::FireLinks || !AreaTrigger::Test ||
            !hooks.HookFunction(AreaTrigger::Test, [this](auto& original, GPointer<AreaTrigger> area, GPointer<std::array<float, 4>> point, GPointer<Character> player)
        {
            const auto room = network.GetRoom();
            // The simulation's streaming anchor never stands in for a human at a door.
            if (room.IsDedicatedServer() && area && !area->Mode &&
                (area->Operation != AreaTrigger::Action::Fire || Shared(*area)))
                return false;
            if (room.Mode == Role::Guest && room.Local < Capacity && area && !area->Mode &&
                area->Operation == AreaTrigger::Action::Fire && Shared(*area))
                return false;
            return original(area, point, player);
        }))
            return false;
        if (!PropAction::Methods || !CompactProp::Methods ||
            !hooks.HookFunction(PropAction::Methods.Get()->Trigger, [this](auto& original, GPointer<ScriptObject> object, GPointer<void> instigator)
        {
            const auto room = network.GetRoom();
            // A late join can replay an ambush after the previous unit has retired.
            // Keep the same passage open on every peer regardless of residency.
            const auto* world = World::Get();
            if ((room.Mode == Role::Host || (room.Mode == Role::Guest && room.Local < Capacity)) &&
                world && object && foundry::fixes::Passages::Closes(*world, *object.As<PropAction>()))
                return;
            original(object, instigator);
        }, Stdcall))
            return false;
        // The native host reaches this virtual for local entries at 0x1C94AA.
        return hooks.HookFunction(AreaTrigger::Methods.Get()->FireLinks, [this](auto& original, GPointer<ScriptObject> object, GPointer<void> instigator)
        {
            if (object && object->Methods.Get() == AreaTrigger::Methods.Get() && network.GetRoom().Mode == Role::Host)
            {
                const auto area = object.As<AreaTrigger>();
                if (area->Armed && !area->Mode && area->Operation == AreaTrigger::Action::Fire)
                    Record(*area);
            }
            original(object, instigator);
        }, Stdcall);
    }

    void AreaHistory::Fire(GPointer<AreaTrigger> area, Character& actor)
    {
        Record(*area);
        area->Armed = 0;
        ScriptObject::FireLinks(area.As<ScriptObject>(), GPointer<Character>::Of(&actor).As<void>());
    }

    bool AreaHistory::Shared(const AreaTrigger& area)
    {
        const auto& object = area.Object;
        for (unsigned i = 0; object.Links && i < object.LinkCount; ++i)
        {
            if (const auto link = object.Links[i])
            {
                const auto methods = link->Methods.Get();
                if (methods == SceneAction::Type31.Get() || methods == SceneAction::Type32.Get())
                    return false;
            }
        }
        return true;
    }

    bool AreaHistory::Index::Match(const MissionObjects& objects, const UnitSlot& slot, const Player& host)
    {
        if (!slot.Active || slot.State != UnitSlot::Ready || !slot.Triggers || slot.Resident < 1 || slot.Resident > 255)
            return false;
        const auto list = std::ranges::find(objects.Triggers, slot.Triggers);
        if (list == objects.Triggers.end())
            return false;
        if (Table == slot.Triggers && Sequence.Unit == slot.Resident && Sequence.Load == host.Load && Sequence.Level == host.Level)
            return Count != 0;

        *this = {};
        Table = slot.Triggers;
        Sequence.Level = host.Level;
        Sequence.Load = host.Load;
        Sequence.Unit = static_cast<std::uint8_t>(slot.Resident);
        const auto count = objects.TriggerCounts[list - objects.Triggers.begin()];
        for (unsigned i = 0; i < count; ++i)
        {
            const auto area = Table[i];
            if (!area || area->Object.Methods.Get() != AreaTrigger::Methods.Get() || area->Mode ||
                area->Operation != AreaTrigger::Action::Fire || !area->Object.ID() || !Shared(*area))
                continue;
            if (Count == Areas.size())
            {
                Count = 0;
                foundry::Logger::Warn("multiplayer: area history exceeds {} entries for unit {}", Areas.size(), slot.Resident);
                return false;
            }
            Areas[Count++] = area;
        }

        auto entries = std::span(Areas).first(Count);
        std::ranges::sort(entries, {}, [](const auto area)
        {
            return area->Object.ID();
        });
        // Confirm the unit's key order before interpreting any network index.
        for (const auto area : entries)
            for (const auto part : area->Object.Key)
                Sequence.Table = std::rotl(Sequence.Table, 7) ^ part;
        return Count != 0;
    }

    void AreaHistory::Reset()
    {
        if (network.GetRoom().Mode == Role::Host)
            for (const auto& index : units)
                if (index.Applied)
                    network.Publish(AreaSequence::Channel(index.Sequence.Unit), {});
        units = {};
    }

    void AreaHistory::Record(const AreaTrigger& area)
    {
        const auto* host = network.GetSample(0);
        const auto* objects = MissionObjects::Get();
        const auto* world = World::Get();
        if (!host || !host->Ready || !objects || !world || world->Level != host->Level || world->LoadState != UnitSlot::Ready)
            return;
        for (const auto& slot : world->Slots)
        {
            auto& index = units[slot.Resident & 1];
            if (!index.Match(*objects, slot, *host))
                continue;
            const auto entries = std::span(index.Areas).first(index.Count);
            const auto it = std::ranges::find(entries, GPointer<const AreaTrigger>::Of(&area).GetAddress(), [](auto trigger)
            {
                return trigger.GetAddress();
            });
            if (it == entries.end())
                continue;
            const auto ordinal = static_cast<std::uint8_t>(it - entries.begin());
            auto& order = index.Sequence;
            if (!std::ranges::contains(std::span(order.Indices).first(index.Applied), ordinal))
            {
                order.Indices[index.Applied++] = ordinal;
                network.Publish(AreaSequence::Channel(order.Unit), order.Encode(index.Applied));
            }
            return;
        }
    }

    void AreaHistory::CatchUp(MissionObjects& objects, World& world, const Player& host)
    {
        for (const auto& slot : world.Slots)
        {
            if (!slot.Active || slot.Resident < world.Unit || slot.Resident > world.Unit + 1)
                continue;
            const auto data = network.GetValue(AreaSequence::Channel(slot.Resident));
            if (data.empty())
                continue;
            auto& index = units[slot.Resident & 1];
            if (!index.Match(objects, slot, host))
                continue;
            auto& order = index.Sequence;
            for (const auto ordinal : order.Pending(data, index.Count, index.Applied))
            {
                const auto area = index.Areas[ordinal];
                order.Indices[index.Applied++] = ordinal;
                if (!area->Armed)
                    continue;
                // Mode zero goes straight from the area's virtual to FireLinks.
                // Never replay a local scene change or a streaming command.
                if (area->Object.Methods.Get() != AreaTrigger::Methods.Get() || area->Mode ||
                    area->Operation != AreaTrigger::Action::Fire || !Shared(*area))
                    continue;
                ScriptObject::FireLinks(area.As<ScriptObject>(), GPointer<Character>::Of(&world.Local).As<void>());
                area->Armed = 0;
                if (world.Transition || world.LoadState != UnitSlot::Ready || !slot.Active || slot.Triggers != index.Table)
                    return;
            }
        }
    }
}
