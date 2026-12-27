#include <multiplayer/campaign/WorldEvents.hpp>

namespace multiplayer::campaign
{
    using namespace black;

    WorldEvents::WorldEvents(API& service, Actors& characters, Combat& shots, const RoomSettings& rules, Armory& supplies) :
        network(service),
        armory(supplies),
        events(service),
        injuries(service, events, supplies, characters, shots),
        projectiles(service, events, characters, shots),
        damage(service, characters, events, shots, projectiles, injuries),
        travel(service, events),
        life(service, travel, events),
        outcome(service, events, life),
        scenery(service, events),
        items(service, events, rules, supplies, injuries),
        objectives(service, events)
    {
    }

    bool WorldEvents::Install(foundry::HookGroup& hooks)
    {
        return injuries.Install(hooks) && items.Install(hooks) && travel.Install(hooks) && scenery.Install(hooks) && damage.Install(hooks) && projectiles.Install(hooks) && objectives.Install(hooks) && life.Install(hooks) && outcome.Install(hooks);
    }

    void WorldEvents::Prepare(Player& local)
    {
        objectives.Prepare(local);
        items.Prepare(local);
        events.Prepare(local);
        projectiles.Prepare(local);
        scenery.Prepare(local);
        travel.Prepare(local);
    }

    void WorldEvents::Update(const Player& local, std::uint64_t now)
    {
        injuries.Update(local);
        travel.Update(local);
        life.Update(local, now);
        auto* world = local.Ready ? World::Get() : nullptr;
        auto* game = Game::Get();
        if (!world || !game || game->Next || !game->IsInMission() || world->Transition || world->LoadState != UnitSlot::Ready)
            return;
        const auto room = network.GetRoom();
        outcome.Update(local, *game, now);
        // A late baseline must never replace the final report during the fade.
        if (game->Next || room.Local >= Capacity || (game->MissionState.Flags & 2) || game->MissionState.Phase.Get() == &game->Ending || !objectives.Update(local, *world, now))
            return;
        items.Update(local, now);
        scenery.Update(local, *world);
        for (std::uint8_t source = 0; source < Capacity; ++source)
        {
            Event event;
            for (unsigned i = 0; i < 16 && events.Take(source, local, event); ++i)
            {
                switch (event.Type())
                {
                case Operation::Wound:
                case Operation::Treat:
                    injuries.Receive(event, *world);
                    break;
                case Operation::Revive:
                    life.Confirm(event);
                    break;
                case Operation::Item:
                    items.Receive(source, event);
                    break;
                case Operation::Prop:
                    scenery.Receive(event, *world);
                    break;
                case Operation::Death:
                    damage.Apply(event, *world);
                    break;
                case Operation::Melee:
                    damage.Strike(event, *world, now);
                    break;
                case Operation::Flow:
                    outcome.Apply(event);
                    if (game->Next || (game->MissionState.Flags & 2))
                        return;
                    break;
                case Operation::Projectile:
                    if (projectiles.Apply(event, local, armory, now) && room.Mode == Role::Host)
                        events.Post(event, true);
                    break;
                case Operation::Impact:
                    projectiles.Confirm(event);
                    break;
                case Operation::Crossing:
                    travel.Revisit(event, *world);
                    if (world->Transition || game->Next || (game->MissionState.Flags & 3))
                        return;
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
