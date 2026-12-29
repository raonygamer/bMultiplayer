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
        /// @param local Living host, or null while spectating or running a dedicated server.
        /// @param pool Live characters, including remote partners.
        /// @param position Authored entrance.
        /// @return Whether any living body is too close to admit a reinforcement.
        bool Blocked(const Character* local, const CharacterPool& pool, const Vector4& position)
        {
            return (local && Occupied(local->Position, position, 2.f)) ||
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

        /// @param point Candidate after the triggering script has returned.
        /// @return Whether this entrance describes a single arrival. Leave native
        /// continuous patrols and finite refill chains on their own timers.
        bool SingleArrival(const CharacterSpawn& point)
        {
            return Armed(&point) && point.Object.Key != Identity{} && point.Definition &&
                   point.Definition->Kind >= CharacterDefinition::FirstEnemy && point.Definition->Kind <= CharacterDefinition::LastEnemy &&
                   point.Remaining != CharacterSpawn::Unlimited && (point.Record->Count == 1 || point.Mode) &&
                   point.Delay < SpawnRecord::Never && (!point.Actor || point.Actor->LifeState > 1);
        }

        /// @param point One member of an attack while all countdowns still have their authored values.
        /// @return The part of this entrance that survives streaming and actor recycling.
        WaveSchedule::Arrival Arrival(const CharacterSpawn& point)
        {
            return { point.Object.Key, std::max(0.f, point.Delay), point.Mode || point.Object.LinkCount };
        }

        /// @param point A guard already enabled at unit startup.
        /// @param target Shared mission counter, checked by identity within this activation only.
        /// @return Whether the guard contributes to this counter.
        bool Linked(const CharacterSpawn& point, GPointer<ScriptObject> target)
        {
            for (unsigned i = 0; point.Object.Links && i < point.Object.LinkCount; ++i)
                if (point.Object.Links[i] == target)
                    return true;
            return false;
        }

        /// An opening formation has no start event. Its shared death counter
        /// identifies it without pulling in unrelated guards from the same unit.
        /// @param waves Host reservations.
        /// @param first First member about to start its native countdown.
        /// @param now Current simulation time.
        /// @param scale Population multiplier in quarters.
        void Opening(WaveSchedule& waves, const CharacterSpawn& first, float now, std::uint8_t scale)
        {
            const auto* objects = MissionObjects::Get();
            if (!objects)
                return;

            std::array<WaveSchedule::Arrival, WaveSchedule::Limit> group;
            for (unsigned i = 0; i < first.Object.LinkCount; ++i)
            {
                const auto counter = first.Object.Links[i];
                if (!counter)
                    continue;
                std::size_t count = 0;
                for (const auto& [list, size] : { std::pair{ objects->Spawns, objects->SpawnCount }, std::pair{ objects->OtherSpawns, objects->OtherSpawnCount } })
                {
                    for (unsigned j = 0; list && j < size; ++j)
                    {
                        const auto point = list[j];
                        if (!point || point->Group != first.Group || !SingleArrival(*point) || !point->Record->Enabled || !Linked(*point, counter))
                            continue;
                        if (count == group.size())
                            return;
                        group[count++] = Arrival(*point);
                    }
                }
                if (count >= 2)
                {
                    waves.Begin(std::span(group).first(count), now, scale);
                    return;
                }
            }
        }
    }

    bool Actors::InstallWaves(foundry::HookGroup& hooks)
    {
        if (!CharacterSpawn::Methods || !ScriptObject::FireLinks ||
            !hooks.HookFunction(ScriptObject::FireLinks, [this](auto& original, GPointer<ScriptObject> source, GPointer<void> instigator)
        {
            const auto& rules = settings.Get();
            if (!rules || rules->EnemyCount == ServerRules::Unit || !source || !source->Links || source->LinkCount < 2 || network.GetRoom().Mode != Role::Host)
                return original(source, instigator);

            // Only consider entrances this exact event switches on. A frame can
            // fire several unrelated relays, each with a different stagger.
            std::array<GPointer<CharacterSpawn>, WaveSchedule::Limit> candidates;
            std::size_t size = 0;
            for (unsigned i = 0; i < source->LinkCount; ++i)
            {
                const auto link = source->Links[i];
                if (!link || link->Methods.Get() != CharacterSpawn::Methods.Get())
                    continue;
                const auto point = link.As<CharacterSpawn>();
                if (point->Enabled)
                    continue;
                if (size == candidates.size())
                    return original(source, instigator);
                candidates[size++] = point;
            }
            if (size < 2)
                return original(source, instigator);

            const auto scale = rules->EnemyCount;
            original(source, instigator);
            const auto* world = World::Get();
            if (!world)
                return;
            std::array<WaveSchedule::Arrival, WaveSchedule::Limit> attack;
            std::size_t arrivals = 0;
            for (const auto point : std::span(candidates).first(size))
                if (SingleArrival(*point))
                    attack[arrivals++] = Arrival(*point);
            waves.Begin(std::span(attack).first(arrivals), world->Timer.Time, scale);
        }))
            return false;

        if (!hooks.HookFunction(CharacterSpawn::Update, [this](auto& original, GPointer<CharacterSpawn> point)
        {
            if (!point || point->Object.Key == Identity{} || !point->Definition || point->Definition->Kind > CharacterDefinition::LastEnemy)
                return original(point);
            if (IsFollowing())
                return;
            const auto& rules = settings.Get();
            if (!rules || (rules->EnemyCount == ServerRules::Unit && waves.Empty()) || !SingleArrival(*point) || network.GetRoom().Mode != Role::Host)
                return original(point);
            const auto* world = World::Get();
            if (!world)
                return original(point);
            const auto now = world->Timer.Time;
            auto* entry = waves.Find(point->Object.Key);
            if (!entry && point->Record->Enabled && point->Object.LinkCount && point->Object.Links &&
                point->Remaining == point->Record->Count && point->Delay == point->Record->Delay)
            {
                Opening(waves, *point, now, rules->EnemyCount);
                entry = waves.Find(point->Object.Key);
            }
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
        }))
            return false;
        return hooks.HookFunction(CharacterSpawn::Spawn, [this](auto& original, GPointer<CharacterSpawn> point)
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
        const auto* local = world.Local.LifeState == Character::Alive && !network.GetRoom().IsDedicatedServer() ? &world.Local : nullptr;
        const auto& origin = point.Record->Placement;
        if (!Blocked(local, pool, origin))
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
            if (distance < nearest && std::abs(position[1] - origin[1]) <= 1.25f && !Blocked(local, pool, position))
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
