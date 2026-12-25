#include <multiplayer/campaign/Actors.hpp>

#include <foundry/black/CharacterModels.hpp>
#include <foundry/black/Sound.hpp>

#include <algorithm>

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
    }

    void Actors::InstallWaves(foundry::HookGroup& hooks)
    {
        hooks.HookFunction(CharacterSpawn::Spawn, [this](auto& original, GPointer<CharacterSpawn> point)
        {
            const auto& rules = settings.Get();
            if (!rules || (rules->EnemyCount == ServerRules::Unit && rules->EnemyHealth == ServerRules::Unit) ||
                network.GetRoom().Mode != Role::Host || !point || !point->Definition || point->Object.Key == Identity{} ||
                point->Definition->Kind < CharacterDefinition::FirstEnemy || point->Definition->Kind > CharacterDefinition::LastEnemy)
                return original(point);

            // Update at 0x1B30D2 advances the point's count and delay on success.
            // Consume a skipped opportunity there, without disabling future triggers.
            auto next = spawnRate;
            const auto amount = next.Take(rules->EnemyCount, point->Mode || point->Object.LinkCount);
            if (amount && !original(point))
                return false;
            spawnRate = next;
            if (!amount || !point->Actor || !IsEnemy(*point->Actor))
                return true;
            point->Actor->Health *= ServerRules::Scale(rules->EnemyHealth);
            auto* world = World::Get();
            if (amount == 1 || !world)
                return true;
            if (!pendingWaves)
                waves = {};
            for (auto& wave : waves)
                if (!wave.Remaining || wave.Source == point->Object.Key)
                {
                    wave = { point->Object.Key, world->Timer.Time + 20.f, amount - 1 };
                    pendingWaves = true;
                    break;
                }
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

    bool Actors::Recruit(const CharacterSpawn& point, Identity key)
    {
        auto* manager = AIManager::Get();
        if (!manager || point.Definition->Kind < CharacterDefinition::FirstEnemy)
            return false;
        // A reinforcement inherits the point's loadout and orders, never its
        // links, tracked actor or death triggers.
        const auto actor = CharacterSpawn::Create(nullptr, 0, point.Group, point.Tag, GPointer<std::uint32_t>::Of(&manager->SpawnContext), point.Definition, point.Data, point.Order[0], point.Order[1]);
        if (!actor || !actor->Brain || actor->Brain->Body != actor)
            return false;
        actor->Object.Key = key;
        if (network.GetRoom().Mode == Role::Host && settings.Get())
            actor->Health *= ServerRules::Scale(settings.Get()->EnemyHealth);
        return true;
    }

    void Actors::Reinforce(World& world)
    {
        nextWave = lastUpdate + 250;
        const auto* objects = MissionObjects::Get();
        const auto* pool = CharacterPool::Get();
        const auto* ai = AIManager::Get();
        if (!objects || !pool || !ai || !settings.Get() || settings.Get()->EnemyCount <= ServerRules::Unit)
        {
            pendingWaves = false;
            return;
        }
        // Keep two controllers available for the campaign and stagger arrivals.
        if (!ai->Free || !ai->Free->NextFree || !ai->Free->NextFree->NextFree || pool->Count + 2 >= pool->Capacity || FreeBehaviours(*ai) <= 2)
            return;
        pendingWaves = false;
        for (auto& wave : waves)
        {
            if (!wave.Remaining)
                continue;
            const auto point = FindSpawn(*objects, wave.Source);
            if (world.Timer.Time >= wave.Ends || !point || !Resident(world, *pool, *point))
            {
                wave = {};
                continue;
            }
            pendingWaves = true;
            const auto& position = point->Record->Placement;
            if (Occupied(world.Local.Position, position, 2.f) || std::ranges::any_of(pool->Active(), [&](const auto& actor)
            {
                return actor && actor->LifeState == Character::Alive && Occupied(actor->Position, position, IsPartner(actor->Object.Key) ? 2.f : .95f);
            }))
                continue;
            const auto key = ReinforcementKey(wave.Source, ++waveSerial);
            if (!Find(key) && Recruit(*point, key))
                --wave.Remaining;
            return;
        }
    }

    bool Actors::YieldReinforcement(CharacterPool& pool, const Character* incoming)
    {
        for (auto body : pool.Active())
            if (body && body.Get() != incoming && IsReinforcement(body->Object.Key) && body->Brain && body->Brain->IsRunning() && !body->Brain->Remove)
            {
                CharacterPool::Release(GPointer<CharacterPool>::Of(&pool), body);
                return true;
            }
        return false;
    }
}
