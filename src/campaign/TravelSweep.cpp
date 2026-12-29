#include <multiplayer/campaign/Travel.hpp>

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Volume.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// @param feet One position on a partner's authoritative path.
        /// @return Whether all components fit within the title's world.
        bool InWorld(const Vector& feet)
        {
            return std::ranges::all_of(feet, [](float value)
            {
                return std::abs(value) < 32768.f;
            });
        }

    }

    void Travel::Sweep(MissionObjects& objects, World& world, std::uint8_t slot, Walker& walker, const Vector& start, const Vector& end, Character& actor)
    {
        for (std::size_t list = 0; list < objects.Triggers.size(); ++list)
        {
            const auto areas = objects.Triggers[list];
            const auto& spare = world.Slots[1 - world.GetSlot()];
            // BLACK can arm the next unit's scripts before the party crosses
            // the door. Spetriniv starts its last objective in that overlap.
            const bool adjacent = spare.Active && spare.State == UnitSlot::Ready &&
                                  world.Unit + 1 == spare.Resident && spare.Triggers.Get() == areas.Get();
            const bool active = adjacent || areas.Get() == world.Slots[world.GetSlot()].Triggers.Get();
            for (unsigned index = 0; areas && index < objects.TriggerCounts[list]; ++index)
            {
                const auto area = areas[index];
                if (!area || area->Object.Methods.Get() != AreaTrigger::Methods.Get() || area->Mode != 0)
                    continue;
                const bool advance = area->Operation == AreaTrigger::Action::Advance;
                // A peer can reach the next activation gate while the previous
                // unit is still held. A gap in the path loses the earlier crossing.
                // Test that second gate against its resident unit on the server.
                const bool beyond = adjacent && area->Operation == AreaTrigger::Action::Activate;
                const bool activate = active && !adjacent && area->Operation == AreaTrigger::Action::Activate;
                if (!advance && !beyond && !activate && (!active || !area->Armed || area->Operation != AreaTrigger::Action::Fire))
                    continue;

                const Volume box(area->Inverse, area->Half);
                if ((advance || beyond) && walker.Reached.Target && walker.Reached.Key == area->Object.ID() && box.Returned(end, walker.Reached.Direction))
                {
                    walker.Reached = {};
                    continue;
                }
                if (!box.Crosses(start, end, area->Minimum, actor.Height, area->PointOnly != 0))
                    continue;
                if (activate)
                {
                    if (AreaTrigger::Unit(area) == world.Unit)
                        walker.Activate = world.Unit;
                    continue;
                }
                if (advance || beyond)
                {
                    if (walker.Reached.Target <= world.Unit)
                    {
                        const int next = AreaTrigger::Unit(area);
                        if (next == world.Unit + 1)
                            walker.Reached = Enter(slot, { area->Object.ID(), next, box.Direction(start, end) });
                    }
                    continue;
                }
                if (AreaHistory::Shared(*area))
                {
                    history.Fire(area, actor);
                    if (world.Transition || world.LoadState != UnitSlot::Ready)
                        return;
                }
            }
        }
    }

    void Travel::Walk(MissionObjects& objects, World& world)
    {
        const auto room = network.GetRoom();
        const auto* local = network.GetSample(room.Local);
        if (!local || !local->Ready || local->Joining || local->Level != world.Level || world.Transition || world.LoadState != UnitSlot::Ready || !world.Definition)
            return;
        if (room.Mode == Role::Guest)
        {
            if (const auto* owner = network.GetSample(0); owner && owner->Ready && owner->Level == local->Level)
                history.CatchUp(objects, world, *owner);
            return;
        }
        if (room.Mode != Role::Host)
            return;
        for (std::uint8_t slot = 1; slot < room.RouteLimit(); ++slot)
        {
            auto& walker = walkers[slot];
            const auto* partner = network.GetPlayer(slot);
            if (slot == room.Local || !partner || !partner->Ready || partner->Joining || partner->Down ||
                partner->Level != world.Level || partner->Unit != world.Unit)
            {
                walker = {};
                continue;
            }
            const auto* path = network.GetPath(slot);
            if (!path || path->First == path->End)
            {
                walker = {};
                continue;
            }
            const auto id = network.GetParticipant(slot);
            bool landing = walker.Participant != id || walker.Load != partner->Load || walker.Next > path->End;
            if (landing)
                walker = { id, partner->Load, path->End - 1, {} };
            if (walker.Next < path->First)
                walker = { id, partner->Load, path->First, {} };
            if (walker.Next >= path->End)
                continue;
            auto* actor = actors.Partner(slot);
            if (!actor)
                continue;
            while (walker.Next < path->End)
            {
                const auto step = walker.Next++;
                const auto& end = path->Points[step % path->Points.size()];
                const bool origin = landing || step == path->First;
                const auto& start = origin ? end : path->Points[(step - 1) % path->Points.size()];
                landing = false;
                const bool continuous = !origin && Volume::Continuous(start, end);
                if (!continuous)
                    walker.Reached = {};
                if (!InWorld(end))
                    continue;
                Sweep(objects, world, slot, walker, continuous ? start : end, end, *actor);
                if (world.Transition || world.LoadState != UnitSlot::Ready)
                    return;
            }
        }
    }
}
