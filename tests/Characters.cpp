#include "Scenario.hpp"

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/SpawnRate.hpp>

#include <foundry/GAddress.hpp>
#include <foundry/GAllocator.hpp>
#include <foundry/black/AI.hpp>
#include <foundry/black/Collision.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/MissionObjects.hpp>
#include <foundry/black/Physics.hpp>
#include <foundry/black/UnitProp.hpp>

#include <algorithm>
#include <array>
#include <bitset>

namespace multiplayer::tests
{
    using namespace black;
    using namespace foundry::debug::http;

    namespace
    {
        /// Input sphere and list passed through the title mapping on a 16-byte boundary.
        struct Search
        {
            Vector4 Sphere;    ///< Position and search radius.
            ThreatList Nearby; ///< Output of 0x1C30D0.
        };
    }

    void Scenario::Observe()
    {
        if (!watching)
            return;
        const auto* game = Game::Get();
        if (!game || !game->IsInMission())
            return;
        const auto* ai = AIManager::Get();
        const auto* objects = MissionObjects::Get();
        if (!ai || !objects)
            return;
        for (const auto& brain : ai->Brains)
        {
            if (!brain.IsRunning() || brain.Remove || !brain.Body || !campaign::Actors::IsEnemy(*brain.Body))
                continue;
            const auto& actor = *brain.Body;
            const auto key = actor.Object.ID();
            if (!key || actor.LifeState != Character::Alive || actor.Health <= 0)
                continue;
            if (continued && key == interrupted && static_cast<std::size_t>(brain.Selected) < brain.Targets.size() && brain.Targets[brain.Selected].ID >= 0)
                reacquired = true;
            if (observed.contains(key) || observed.size() >= 128)
                continue;
            if (campaign::IsReinforcement(actor.Object.Key))
            {
                if (const auto source = campaign::Actors::FindSpawn(*objects, actor.Object.Key))
                    observed.emplace(key, Arrival{ source->Object.ID(), actor.Position });
            }
            else
                observed.emplace(key, Arrival{ key, actor.Position });
        }
    }

    JSON Scenario::Impact(World& world, unsigned slot, unsigned index, std::string_view kind)
    {
        if (world.Transition || slot >= Capacity)
            return { { "error", "invalid collision context" } };
        auto* victim = slot ? campaign::Actors::Find(PartnerKey(slot)) : &world.Local;
        if (!victim || victim->LifeState != Character::Alive)
            return { { "error", "missing victim" } };
        const auto& unit = world.Slots[world.GetSlot()];
        if (!unit.Compact || unit.CompactCount <= 0 || index >= static_cast<unsigned>(unit.CompactCount))
            return { { "error", "unknown prop" } };
        auto& item = unit.Compact[index];
        const auto collider = item.Object.Physics;
        if (!item.Object.Active || item.State < 0 || !collider)
            return { { "error", "inactive prop" } };
        const auto assembly = collider->Assembly;
        if (!assembly || !assembly->Count || !assembly->Fixtures)
            return { { "error", "unregistered prop" } };
        const auto physical = assembly->Fixtures->Body;
        if (!physical || !physical->World || !(physical->World->Rate > 0))
            return { { "error", "missing solver body" } };

        // Stage one collision on the title thread, restore the prop before
        // the next solver pass and leave every damage decision to BLACK.
        const auto flags = physical->Flags;
        const auto velocity = physical->Linear;
        const auto position = item.Object.Position;
        const auto step = 1.f / physical->World->Rate;
        physical->Flags |= 4;
        physical->Linear = { (kind == "away" ? -2.f : 2.f) * step, 0, 0 };
        if (kind == "crush")
            physical->Linear = { 0, -6.f * step, 0 };
        item.Object.Position = victim->Position;
        if (kind == "crush")
            item.Object.Position[1] += 1.f;
        else
            item.Object.Position[0] -= 1.f;
        const auto force = kind == "weak" ? 999.f : 1100.f;
        const auto object = GPointer<UnitProp>::Of(&item.Object).As<void>();
        const auto target = GPointer<Character>::Of(victim);
        if (slot)
            Character::Impact(target, 0, 0, force, object);
        else
            Character::PlayerImpact(target, 0, 0, force, object);
        physical->Flags = flags;
        physical->Linear = velocity;
        item.Object.Position = position;
        return { { "prop", index }, { "protected", victim->Invulnerable }, { "slot", slot } };
    }

    JSON Scenario::Threats(std::uint64_t id)
    {
        const auto* pool = CharacterPool::Get();
        if (!pool || !id || !ThreatList::Nearest || !ThreatList::Gather)
            return {};
        for (auto actor : pool->Active())
        {
            if (!actor || !actor->Brain || !actor->Brain->IsRunning() || actor->Brain->Remove || actor->Object.ID() != id)
                continue;
            auto block = foundry::GAllocator::Allocate(sizeof(Search) + 15);
            if (!block)
                return {};
            auto scratch = GPointer<Search>((block.GetAddress() + 15) & ~15u);
            *scratch = {};
            scratch->Sphere = actor->Position;
            scratch->Sphere[3] = .5f;
            const auto position = GPointer<Vector4>::Of(&scratch->Sphere);
            const auto enemy = ThreatList::Nearest(position);
            ThreatList::Gather(GPointer<ThreatList>::Of(&scratch->Nearby), position);
            const auto result = scratch->Nearby;
            foundry::GAllocator::Free(block);
            return { { "nearest", enemy ? enemy->Object.ID() : 0 }, { "points", std::span(result.Points).first(std::min<std::size_t>(result.Count, result.Points.size())) } };
        }
        return {};
    }

    JSON Scenario::FormationTargets()
    {
        const auto* pool = CharacterPool::Get();
        auto* world = World::Get();
        if (!pool || !world)
            return {};
        const auto actors = pool->Active();
        const auto found = std::ranges::find_if(actors, [](auto actor)
        {
            return actor && actor->Brain && actor->Brain->IsRunning() && !actor->Brain->Remove && actor->LifeState == Character::Alive;
        });
        if (found == actors.end())
            return {};
        const auto follower = (*found)->Brain;

        // No live formation is changed. The original and repaired inputs differ
        // only at the particular link the title is about to dereference.
        auto block = foundry::GAllocator::Allocate(sizeof(Formation) + sizeof(FormationMember) + sizeof(Vector4) + 15);
        if (!block)
            return {};
        auto group = GPointer<Formation>((block.GetAddress() + 15) & ~15u);
        auto result = GPointer<Vector4>(group.GetAddress() + sizeof(Formation));
        auto member = GPointer<FormationMember>(result.GetAddress() + sizeof(Vector4));
        *group = {};
        *member = {};
        group->Leader = GPointer<Character>::Of(&world->Local);
        group->Target = group->PlayerTarget = world->Local.Position;
        group->Target[2] += 3;
        member->Brain = follower;
        member->Anchor = group->Leader;
        member->Offset = { 2, 0, 1, 0 };
        member->Group = group;
        const auto normal = *FormationMember::Destination(member, result);
        member->Anchor = {};
        const auto repaired = *FormationMember::Destination(member, result);
        const bool preserved = !member->Anchor;
        group->Leader = {};
        const auto alone = *FormationMember::Destination(member, result);
        member->Group = {};
        const auto removed = *FormationMember::Destination(member, result);
        foundry::GAllocator::Free(block);
        return { { "normal", normal }, { "repaired", repaired }, { "preserved", preserved }, { "alone", alone }, { "removed", removed }, { "position", follower->Body->Position } };
    }

    JSON Scenario::Saturate()
    {
        auto* ai = AIManager::Get();
        auto* pool = CharacterPool::Get();
        if (!ai || !pool || !ai->Used || !ai->Count || ai->Count > 64 || pool->Count >= pool->Capacity)
            return {};
        // Simulate pressure only during the native room check. Never replace
        // a live actor's entry or reclaim a slot the title just released.
        std::bitset<64> reserved;
        for (unsigned i = 0; i < ai->Count; ++i)
        {
            if (ai->Used[i])
                continue;
            reserved.set(i);
            ai->Used[i] = 1;
        }
        const auto before = pool->Count;
        const bool room = CharacterPool::MakeRoom(GPointer<CharacterPool>::Of(pool));
        for (unsigned i = 0; i < ai->Count; ++i)
            if (reserved.test(i))
                ai->Used[i] = 0;
        return { { "reserved", reserved.count() }, { "room", room }, { "before", before }, { "after", pool->Count } };
    }
}
