#include <multiplayer/campaign/WorldEvents.hpp>

namespace multiplayer::campaign
{
    using namespace black;

    WorldEvents::WorldEvents(API& service, Actors& characters, const Combat& shots) :
        network(service),
        events(service),
        projectiles(service, events, characters),
        damage(service, characters, events, shots, projectiles),
        travel(service, events),
        life(service, travel),
        outcome(service, events, life),
        scenery(service, events),
        objectives(service, events)
    {
    }

    bool WorldEvents::Install(foundry::HookGroup& hooks)
    {
        return travel.Install(hooks) && scenery.Install(hooks) && damage.Install(hooks) && projectiles.Install(hooks) && objectives.Install(hooks) && life.Install(hooks) && outcome.Install(hooks);
    }

    void WorldEvents::Prepare(Player& local)
    {
        objectives.Prepare(local);
        events.Prepare(local);
        projectiles.Prepare(local);
        scenery.Prepare(local);
        travel.Prepare(local);
    }

    void WorldEvents::Update(const Player& local, std::uint64_t now)
    {
        travel.Update(local, now);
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
        scenery.Update(local, *world);
        for (std::uint8_t source = 0; source < Capacity; ++source)
        {
            Event event;
            for (unsigned i = 0; i < 16 && events.Take(source, local, event); ++i)
            {
                switch (event.Type())
                {
                case Operation::Prop:
                    scenery.Receive(event, *world);
                    break;
                case Operation::Death:
                    damage.Apply(event, *world);
                    break;
                case Operation::Melee:
                    damage.Strike(event, *world);
                    break;
                case Operation::Flow:
                    outcome.Apply(event);
                    if (game->Next || (game->MissionState.Flags & 2))
                        return;
                    break;
                case Operation::Projectile:
                    if (projectiles.Apply(event, local) && room.Mode == Role::Host)
                        events.Post(event, true);
                    break;
                case Operation::RocketImpact:
                    projectiles.Confirm(event);
                    break;
                case Operation::Crossing:
                    travel.Revisit(event, *world);
                    if (world->Transition || game->Next || (game->MissionState.Flags & 3))
                        return;
                    break;
                case Operation::Objective:
                    if (objectives.Apply(event, *world) && room.Mode == Role::Host)
                        events.Post(event, true);
                    break;
                default:
                    break;
                }
            }
        }
    }
}
