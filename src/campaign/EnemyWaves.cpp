#include <multiplayer/campaign/Actors.hpp>

#include <foundry/black/CharacterModels.hpp>
#include <foundry/black/Sound.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// @param feet Native actor origin.
        /// @param point Spawn placement, including heading in the fourth component.
        /// @param radius Clearance in metres.
        /// @return Whether an incoming actor could overlap this body.
        bool Occupied(const Vector4& feet, const Vector4& point, float radius)
        {
            const float x = feet[0] - point[0], y = feet[1] - point[1], z = feet[2] - point[2];
            return x * x + y * y + z * z < radius * radius;
        }

        /// Test a spawn against the player and every active controller.
        /// @param world Active mission.
        /// @param pool Live characters, including remote partners.
        /// @param position Authored entrance.
        /// @return Whether any living body is too close to admit a reinforcement.
        bool Blocked(const World& world, const CharacterPool& pool, const Vector4& position)
        {
            return Occupied(world.Local.Position, position, 2.f) ||
                   std::ranges::any_of(pool.Active(), [&](const auto& actor)
            {
                return actor && actor->LifeState == Character::Alive && Occupied(actor->Position, position, IsPartner(actor->Object.Key) ? 2.f : .95f);
            });
        }

        /// @param point Current script object, if resident.
        /// @return Whether the script still permits an arrival at this entrance.
        bool Armed(const CharacterSpawn* point)
        {
            return point && point->Enabled && point->Allowed && point->Open && point->Remaining && point->Record;
        }
    }

    void Actors::InstallWaves(foundry::HookGroup& hooks)
    {
        hooks.HookFunction(CharacterSpawn::Update, [this](auto& original, GPointer<CharacterSpawn> point)
        {
            if (!point || point->Object.Key == Identity{} || !point->Definition || point->Definition->Kind > CharacterDefinition::LastEnemy)
                return original(point);
            if (IsFollowing())
                return;
            const auto& rules = settings.Get();
            if (!rules || (rules->EnemyCount == ServerRules::Unit && waves.Empty()) || !point->Enabled || !point->Remaining ||
                !point->Allowed || !point->Open || point->Definition->Kind < CharacterDefinition::FirstEnemy ||
                point->Remaining == CharacterSpawn::Unlimited || !point->Record || point->Delay >= SpawnRecord::Never ||
                (point->Actor && point->Actor->LifeState <= 1) || network.GetRoom().Mode != Role::Host)
                return original(point);
            auto* world = World::Get();
            if (!world)
                return original(point);

            // Capture the activation, not the first successful spawn. A single
            // Treneska attack uses delays of zero, five, ten and fifteen seconds.
            const auto now = world->Timer.Time;
            auto* entry = waves.Begin(point->Object.Key, point->Group, now, std::max(0.f, point->Delay), rules->EnemyCount, point->Mode || point->Object.LinkCount);
            if (!entry)
                return original(point);
            if (waves.Hold(*entry, now))
                return;
            // Leave the original countdown, actor, order and death routes to
            // the script. A full pool retries without spending another wave.
            const auto remaining = point->Remaining;
            original(point);
            if (remaining != point->Remaining || !point->Enabled)
                waves.Release(*entry);
        });
        hooks.HookFunction(CharacterSpawn::Spawn, [this](auto& original, GPointer<CharacterSpawn> point)
        {
            const auto& rules = settings.Get();
            if (!rules || (waves.Empty() && rules->EnemyHealth == ServerRules::Unit) ||
                network.GetRoom().Mode != Role::Host || !point || !point->Definition || point->Object.Key == Identity{} ||
                point->Definition->Kind < CharacterDefinition::FirstEnemy || point->Definition->Kind > CharacterDefinition::LastEnemy)
                return original(point);

            // Returning success consumes an optional wave through the game's
            // own spawn accounting at 0x1B30D2.
            if (const auto* entry = waves.Find(point->Object.Key); entry && waves.Skip(*entry))
                return true;
            if (!original(point))
                return false;
            if (point->Actor && IsEnemy(*point->Actor))
                point->Actor->Health *= ServerRules::Scale(rules->EnemyHealth);
            return true;
        });
    }

    bool Actors::Resident(const World& world, const CharacterPool& pool, const CharacterSpawn& point)
    {
        if (!point.Definition || !point.Definition->Profile || !point.Allowed || !point.Data || !point.Record)
            return false;
        const auto kind = point.Definition->Kind;
        if (kind < CharacterDefinition::FirstEnemy)
            return true;
        if (kind > CharacterDefinition::LastEnemy || !world.GunSounds)
            return false;
        const auto type = AIBrain::FirstEnemy + kind - CharacterDefinition::FirstEnemy;
        if (!pool.Types[type].Body)
            return false;
        // The pool may still reference a model in an unloaded unit.
        const auto shared = world.GunSounds->Characters;
        return (shared && shared->Has(type)) || std::ranges::any_of(world.Slots, [type](const UnitSlot& slot)
        {
            return slot.State == UnitSlot::Ready && slot.Active && slot.Stage && slot.Stage->Models && slot.Stage->Models->Has(type);
        });
    }

    const CharacterSpawn* Actors::Entrance(const World& world, const CharacterPool& pool, const MissionObjects& objects, const WaveSchedule::Entry& entry, const CharacterSpawn& point)
    {
        const auto& origin = point.Record->Placement;
        if (!Blocked(world, pool, origin))
            return &point;

        // Only reuse an entrance from a fallen member of this pass. A single
        // activation can cover both sides of the map or different storeys.
        const CharacterSpawn* best = nullptr;
        float nearest = 5.f * 5.f;
        for (const auto& other : waves.Entries())
        {
            if (!waves.CanReuse(entry, other, world.Timer.Time))
                continue;
            const auto candidate = FindSpawn(objects, other.Source);
            if (!Armed(candidate.Get()) || candidate->Group != point.Group)
                continue;
            const auto& position = candidate->Record->Placement;
            const float x = position[0] - origin[0], z = position[2] - origin[2];
            const float distance = x * x + z * z;
            if (distance < nearest && std::abs(position[1] - origin[1]) <= 1.25f && !Blocked(world, pool, position))
            {
                nearest = distance;
                best = candidate.Get();
            }
        }
        return best;
    }

    bool Actors::Recruit(const CharacterSpawn& point, Identity key, const Vector4* placement)
    {
        auto* manager = AIManager::Get();
        if (!manager || point.Definition->Kind < CharacterDefinition::FirstEnemy || (placement && !PrepareTarget()))
            return false;
        // A reinforcement inherits the point's loadout and orders, never its
        // links, tracked actor or death triggers.
        const auto actor = CharacterSpawn::Create(nullptr, 0, point.Group, point.Tag, GPointer<std::uint32_t>::Of(&manager->SpawnContext), point.Definition, point.Data, point.Order[0], point.Order[1]);
        if (!actor || !actor->Brain || actor->Brain->Body != actor)
            return false;
        actor->Object.Key = key;
        if (placement)
        {
            // The brain retains its source record. Never edit the record or
            // borrow another point's loadout, orders or script links.
            *target = *placement;
            Character::Place(actor, target);
        }
        if (network.GetRoom().Mode == Role::Host && settings.Get())
            actor->Health *= ServerRules::Scale(settings.Get()->EnemyHealth);
        return true;
    }

    void Actors::Reinforce(World& world)
    {
        nextWave = lastUpdate + 150;
        const auto* objects = MissionObjects::Get();
        const auto* pool = CharacterPool::Get();
        const auto* ai = AIManager::Get();
        if (!objects || !pool || !ai || !settings.Get())
            return;
        const auto now = world.Timer.Time;
        for (auto& entry : waves.Entries())
        {
            if (entry.Source == Identity{})
                continue;
            const auto point = FindSpawn(*objects, entry.Source);
            if (!Armed(point.Get()))
            {
                waves.Release(entry);
                continue;
            }
            if (entry.Cleared)
                continue;
            if (entry.Soldier != Identity{})
            {
                const auto* actor = Find(entry.Soldier);
                entry.Cleared = !actor || actor->LifeState > 1;
                continue;
            }
            if (!waves.Due(entry, now))
                continue;

            // Keep room for mission attacks when filling out ambient patrols.
            // The attacks themselves can use both reserved controllers.
            const bool objective = point->Mode || point->Object.LinkCount;
            const auto reserveSlots = objective ? 0u : 2u;
            if (!ai->Free || (!objective && (!ai->Free->NextFree || !ai->Free->NextFree->NextFree)) || pool->Count + reserveSlots >= pool->Capacity ||
                FreeBehaviours(*ai) <= reserveSlots || !Resident(world, *pool, *point))
            {
                waves.Retry(entry, now);
                continue;
            }
            const auto* entrance = Entrance(world, *pool, *objects, entry, *point);
            if (!entrance)
            {
                waves.Retry(entry, now);
                continue;
            }
            const auto key = ReinforcementKey(entry.Source, ++waveSerial);
            if (!Find(key) && Recruit(*point, key, entrance == point.Get() ? nullptr : &entrance->Record->Placement))
                entry.Soldier = key;
            else
                waves.Retry(entry, now);
        }
        waves.Advance(now);
    }

}
