#include <multiplayer/campaign/WorldEvents.hpp>

namespace multiplayer::campaign
{
    using namespace black;

    WorldEvents::WorldEvents(API& service, Actors& characters, Combat& shots, const RoomSettings& rules, Armory& supplies) :
        network(service),
        armory(supplies),
        events(service),
        injuries(service, supplies, characters, shots, events, rules),
        projectiles(service, events, characters, shots),
        scores(service),
        damage(service, characters, events, shots, projectiles, injuries, scores),
        travel(service, characters),
        life(service, travel, rules, characters, sight),
        outcome(service, events, life, scores),
        scenery(service, events),
        items(service, events, rules, supplies, injuries, characters, sight),
        objectives(service, events)
    {
    }

    bool WorldEvents::Install(foundry::HookGroup& hooks)
    {
        return injuries.Install(hooks) && items.Install(hooks) && travel.Install(hooks) && scenery.Install(hooks) && damage.Install(hooks) && projectiles.Install(hooks) && objectives.Install(hooks) && life.Install(hooks) && outcome.Install(hooks);
    }

    void WorldEvents::Placed()
    {
        if (auto* world = World::Get())
            travel.Placed(*world);
    }

    void WorldEvents::Prepare(Player& local)
    {
        objectives.Prepare(local);
        items.Prepare(local);
        projectiles.Prepare(local);
        scenery.Prepare(local);
        travel.Prepare(local);
    }

    void WorldEvents::Update(const Player& local, std::uint64_t now, bool allowView)
    {
        injuries.Update(local);
        scores.Update(local);
        travel.Update(local);
        life.Update(local, now, allowView);
        auto* world = local.Ready ? World::Get() : nullptr;
        auto* game = Game::Get();
        if (!world || !game || game->Next || !game->IsInMission() || world->Transition || world->LoadState != UnitSlot::Ready)
            return;
        const auto room = network.GetRoom();
        outcome.Update(local, *game, now);
        if (game->Next || room.Local >= Capacity)
            return;
        // BLACK continues dispatching the final links while fading to results.
        // Keep the resident scene live, but seal the objective report and stop
        // accepting player actions as soon as the mission has been completed.
        const bool ending = (game->MissionState.Flags & 2) || game->MissionState.Phase.Get() == &game->Ending;
        if (!ending)
        {
            if (!objectives.Update(local, *world, now))
                return;
            items.Update(local, now);
        }
        scenery.Update(local, *world, now);
        if (!ending && room.Mode == Role::Host && local.Playing)
            for (std::uint8_t slot = 1; slot < room.RouteLimit(); ++slot)
            {
                projectiles.Input(slot, local, armory, *world, sight);
                damage.Strike(slot, *world, armory, sight);
            }
        for (std::uint8_t source = 0; source < Capacity; ++source)
        {
            Event event;
            for (unsigned i = 0; i < 16 && events.Take(source, local, event); ++i)
            {
                const auto type = event.Type();
                if (ending && type != Operation::Prop && type != Operation::Script && type != Operation::Motion)
                    continue;
                switch (type)
                {
                case Operation::Item:
                    items.Receive(source, event);
                    break;
                case Operation::Prop:
                case Operation::Script:
                case Operation::Motion:
                    scenery.Receive(event, *world, now);
                    break;
                case Operation::Death:
                    damage.Apply(event, *world);
                    break;
                case Operation::Wound:
                    injuries.React(event, world->Local);
                    break;
                case Operation::Flow:
                    outcome.Apply(event);
                    if (game->Next || (game->MissionState.Flags & 2))
                        return;
                    break;
                case Operation::Projectile:
                    projectiles.Apply(event, local);
                    break;
                case Operation::Impact:
                    projectiles.Confirm(event);
                    break;
                case Operation::Objective:
                    objectives.Apply(event, *world);
                    break;
                default:
                    break;
                }
            }
        }
    }
}
