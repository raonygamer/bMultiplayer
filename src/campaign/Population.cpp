#include <foundry/black/CharacterModels.hpp>
#include <foundry/black/Sound.hpp>
#include <foundry/black/Weapon.hpp>
#include <multiplayer/campaign/Actors.hpp>

#include <algorithm>
#include <cstring>

namespace multiplayer::campaign
{
    void Actors::Send()
    {
        std::array<Pose, 15> snapshot{};
        std::size_t size = 0;
        for (const auto& brain : black::AIManager::Get()->Brains)
        {
            if (!brain.IsRunning() || brain.Remove || size == snapshot.size())
                continue;
            const auto& actor = *brain.Body;
            auto& sample = snapshot[size];
            sample.Key = actor.Object.Key;
            sample.Life = static_cast<std::uint8_t>(actor.LifeState);
            sample.Crouch = brain.Crouch;
            sample.Fire = brain.Fire;
            sample.Actions = brain.Melee != 0;
            std::copy_n(actor.Position.begin(), 3, sample.Feet.begin());
            sample.Angles = brain.Angles;
            std::copy_n(brain.Direction.begin(), 3, sample.Movement.begin());
            sample.Rate = brain.Rate;
            sample.Health = actor.Health;
            if (brain.Behaviour)
                std::copy_n(brain.Behaviour->Aim.begin(), 3, sample.Aim.begin());
            if (sample.IsValid())
                ++size;
        }
        // A zero key makes an empty population distinct from a lost datagram.
        if (!size)
        {
            snapshot[0] = {};
            size = 1;
        }
        const Bytes data(reinterpret_cast<const std::uint8_t*>(snapshot.data()), size * sizeof(Pose));
        const auto room = network.GetRoom();
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
            if (room.Members & (1 << slot))
                network.Send(slot, Stream::NPC, data);
    }

    void Actors::Retire(Identity key) noexcept
    {
        retired[nextRetired++ % retired.size()] = key;
    }

    void Actors::Restore()
    {
        for (const auto& control : controls)
        {
            if (!control.Body)
                continue;
            if (auto* body = Find(control.Key); body && body == control.Body.Get() && body->LifeState == black::Character::Alive)
                body->Kinematic = control.Kinematic;
        }
        controls = {};
        retired = {};
        following = false;
        count = 0;
    }

    void Actors::Reconcile(black::World& world, std::uint64_t now)
    {
        const auto* objects = black::MissionObjects::Get();
        auto* pool = black::CharacterPool::Get();
        if (!pool || !objects || !objects->Spawns)
            return;
        for (auto& key : retired)
            if (key != Identity{} && !Lookup(key))
                key = {};
        for (auto& control : controls)
        {
            if (!control.Body)
                continue;
            if (Lookup(control.Key))
            {
                control.Missing = 0;
                continue;
            }
            if (!control.Missing)
                control.Missing = now;
            if (now - control.Missing < 1500)
                continue;
            auto* body = Find(control.Key);
            if (body && body == control.Body.Get() && body->LifeState == black::Character::Alive && body->Group)
                black::CharacterPool::Release(foundry::GPointer<black::CharacterPool>::Of(pool), control.Body);
            control = {};
        }
        if (now < nextSpawn || !world.GunSounds || !world.GunSounds->Characters)
            return;
        nextSpawn = now + 250;
        for (std::size_t i = 0; i < count && pool->Count < pool->Capacity; ++i)
        {
            const auto& pose = poses[i];
            if (pose.Life || pose.Health <= 0 || Find(pose.Key) || std::ranges::contains(retired, pose.Key))
                continue;
            for (unsigned j = 0; j < objects->SpawnCount; ++j)
            {
                auto point = objects->Spawns[j];
                if (!point || point->Object.Key != pose.Key || !point->Definition || !point->Definition->Profile ||
                    !point->Allowed || !point->Data || !point->Record || (point->Actor && point->Actor->LifeState <= 1))
                    continue;
                const auto kind = point->Definition->Kind;
                if (kind > black::CharacterDefinition::LastEnemy)
                    break;
                if (kind >= black::CharacterDefinition::FirstEnemy)
                {
                    const auto type = black::AIBrain::FirstEnemy + kind - black::CharacterDefinition::FirstEnemy;
                    if (!world.GunSounds->Characters->Has(type) || !pool->Types[type].Body)
                        break;
                }
                black::CharacterSpawn::Spawn(point);
                break;
            }
        }
    }

    void Actors::Receive(black::World& world, std::uint64_t now)
    {
        auto* host = network.GetPlayer(0);
        if (!host || !host->Ready || host->Level != world.Level || host->Unit != world.Unit)
        {
            if (following)
                Restore();
            return;
        }
        const auto size = network.Receive(0, Stream::NPC, { reinterpret_cast<std::uint8_t*>(poses.data()), sizeof(poses) });
        if (size && size <= sizeof(poses) && size % sizeof(Pose) == 0)
        {
            count = size / sizeof(Pose);
            following = true;
            lastReceived = now;
            for (std::size_t i = 0; i < count;)
            {
                if (!poses[i].IsValid())
                    poses[i] = poses[--count];
                else
                    ++i;
            }
            Reconcile(world, now);
        }
        else if (following && now - lastReceived > 1500)
            Restore();
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& pose = poses[i];
            auto* body = Find(pose.Key);
            if (!body || pose.Life || body->LifeState != black::Character::Alive)
                continue;
            if (pose.Health > 0)
                body->Health = pose.Health;
            Move(*body, pose.Feet, pose.Angles[0], world.Timer.Delta);
        }
    }
}
