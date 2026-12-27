#include <multiplayer/campaign/Travel.hpp>
#include <multiplayer/campaign/Volume.hpp>

#include <foundry/GAllocator.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// @param feet Untrusted partner position.
        /// @return Whether all components fit within the title's world.
        bool InWorld(const Vector& feet)
        {
            return std::ranges::all_of(feet, [](float value)
            {
                return std::abs(value) < 32768.f;
            });
        }

        /// The title's sweep reads the start from the local character even when another actor is supplied.
        struct Movement
        {
            /// @param player Local character.
            /// @param start Start of the partner's step.
            Movement(Character& player, const Vector& start) :
                Body(player),
                Previous(player.PreviousPosition)
            {
                std::ranges::copy(start, Body.PreviousPosition.begin());
            }

            /// Restore the local sweep even if a script requests a mission change.
            ~Movement()
            {
                Body.PreviousPosition = Previous;
            }

            Character& Body;               ///< Borrowed for one sweep on the title thread.
            std::array<float, 4> Previous; ///< Native start position including the fourth component.
        };
    }

    bool Travel::EnsurePoint()
    {
        if (!point)
        {
            const auto block = foundry::GAllocator::Allocate(31);
            if (!block)
                return false;
            point = GPointer<std::array<float, 4>>((block.GetAddress() + 15) & ~15u);
        }
        return true;
    }

    void Travel::Revisit(const Event& event, World& world)
    {
        if (network.GetRoom().Mode != Role::Host || !event.Actor() || !event.ID() || event.Data[7] != world.Unit ||
            !world.Definition || world.Transition || world.LoadState != UnitSlot::Ready)
            return;
        auto* objects = MissionObjects::Get();
        const auto* guest = network.GetPlayer(event.Actor());
        const auto* path = network.GetPath(event.Actor());
        if (!objects || !guest || !path || !guest->Playing || guest->Down || guest->Joining || guest->Unit != world.Unit ||
            network.GetSampleAge(event.Actor()) > 250)
            return;
        const auto start = protocol::Read<Vector>(event.Data, 18);
        const auto end = protocol::Read<Vector>(event.Data, 30);
        if (!InWorld(start) || !InWorld(end) || !Volume::Observed(*path, start, end) || !EnsurePoint())
            return;
        // A retried step can never advance a unit, rearm a script or move the
        // live walker backwards. Test only the named volume using BLACK's sweep.
        Walker step{};
        Sweep(*objects, world, step, start, end, event.ID());
    }

    void Travel::Sweep(MissionObjects& objects, World& world, Walker& walker, const Vector& start, const Vector& end, std::uint64_t key)
    {
        Movement movement(world.Local, start);
        *point = { end[0], end[1], end[2], world.Local.Position[3] };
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
                if (key && (advance || beyond || area->Object.ID() != key))
                    continue;
                if (!advance && !beyond && (!active || !area->Armed || area->Operation != AreaTrigger::Action::Fire))
                    continue;

                const Volume box(area->Inverse, area->Half);
                if ((advance || beyond) && walker.Reached.Target && walker.Reached.Key == area->Object.ID() && box.Returned(end, walker.Reached.Direction))
                    walker.Reached = {};
                if (!box.Near(start, end))
                    continue;
                if (advance || beyond)
                {
                    if (walker.Reached.Target <= world.Unit && AreaTrigger::Crosses(area, point))
                    {
                        const int next = AreaTrigger::Unit(area);
                        if (next == world.Unit + 1)
                            walker.Reached = { area->Object.ID(), next, box.Direction(start, end) };
                    }
                    continue;
                }
                if (AreaHistory::Shared(*area) && history.Test(area, point, world.Local))
                {
                    area->Armed = 0;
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
            if (world.Transition || world.LoadState != UnitSlot::Ready)
                return;
        }
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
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
            if (!EnsurePoint())
                return;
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
                Sweep(objects, world, walker, continuous ? start : end, end);
                if (world.Transition || world.LoadState != UnitSlot::Ready)
                    return;
            }
        }
    }
}
