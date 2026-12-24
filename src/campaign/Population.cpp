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
        auto& snapshot = poses;
        std::size_t size = 0;
        for (const auto& brain : black::AIManager::Get()->Brains)
        {
            if (!brain.IsRunning() || brain.Remove || IsPartner(brain.Body->Object.Key))
                continue;
            const auto& actor = *brain.Body;
            auto& sample = snapshot[size];
            sample = {};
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
            if (const auto weapon = actor.Carried.Weapon)
            {
                std::copy_n(weapon->Aim.begin(), 3, sample.Aim.begin());
                if (weapon->Primary)
                    sample.Actions |= Magazine::Encode(weapon->Primary->Rounds);
                if (weapon->State >= 0x1B && weapon->State <= 0x1D)
                    sample.Actions |= 1;
            }
            if (brain.Index < wounds.size() && wounds[brain.Index].Key == sample.Key)
                sample.Hit = wounds[brain.Index].Hit;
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

    foundry::GPointer<black::CharacterSpawn> Actors::FindSpawn(const black::MissionObjects& objects, Identity key)
    {
        for (const auto& [list, size] : { std::pair{ objects.Spawns, objects.SpawnCount }, std::pair{ objects.OtherSpawns, objects.OtherSpawnCount } })
        {
            if (!list)
                continue;
            for (unsigned j = 0; j < size; ++j)
                if (list[j] && list[j]->Object.Key == key)
                    return list[j];
        }
        return {};
    }

    void Actors::Reconcile(black::World& world, std::uint64_t now)
    {
        const auto* objects = black::MissionObjects::Get();
        auto* pool = black::CharacterPool::Get();
        if (!pool || !objects || (!objects->Spawns && !objects->OtherSpawns))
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
        if (now < nextSpawn || !world.GunSounds)
            return;
        nextSpawn = now + 250;
        const auto* ai = black::AIManager::Get();
        if (!ai)
            return;
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& pose = poses[i];
            if (pose.Life || pose.Health <= 0 || Find(pose.Key) || std::ranges::contains(retired, pose.Key))
                continue;
            const auto point = FindSpawn(*objects, pose.Key);
            if (!point || !point->Definition || !point->Definition->Profile || !point->Allowed || !point->Data || !point->Record ||
                (point->Actor && point->Actor->LifeState <= 1 && point->Actor->Object.Key == pose.Key))
                continue;
            const auto kind = point->Definition->Kind;
            if (kind > black::CharacterDefinition::LastEnemy)
                continue;
            if (kind >= black::CharacterDefinition::FirstEnemy)
            {
                const auto type = black::AIBrain::FirstEnemy + kind - black::CharacterDefinition::FirstEnemy;
                // The pool retains old entries after a unit is released. Check
                // the resident dictionaries before trusting its body pointer.
                const auto shared = world.GunSounds->Characters;
                const bool resident = std::ranges::any_of(world.Slots, [type](const black::UnitSlot& slot)
                {
                    return slot.State == black::UnitSlot::Ready && slot.Active && slot.Stage && slot.Stage->Models && slot.Stage->Models->Has(type);
                });
                if (!pool->Types[type].Body || (!resident && (!shared || !shared->Has(type))))
                    continue;
            }
            if (!ai->Free && reserve.Extended(*pool))
                return;
            if (!ai->Free || pool->Count >= pool->Capacity || !FreeBehaviours(*ai))
            {
                if (!YieldPartner(*pool) || !ai->Free || pool->Count >= pool->Capacity || !FreeBehaviours(*ai))
                    return;
            }
            black::CharacterSpawn::Spawn(point);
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
