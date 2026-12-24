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
            if (!sample.Life && sample.Health > 0 && brain.Index < wounds.size())
                sample.Hit = Observe(brain.Index, sample.Key);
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

    Reaction& Actors::Observe(unsigned brain, Identity key) noexcept
    {
        auto& wound = wounds[brain];
        if (wound.Key != key)
        {
            wound = { key };
            wound.Hit.Flags = nextGeneration << 1;
        }
        return wound.Hit;
    }

    std::uint8_t Actors::Generation(Identity key) const noexcept
    {
        if (network.GetRoom().Mode == Role::Host)
        {
            for (const auto& wound : wounds)
                if (wound.Key == key)
                    return wound.Hit.Generation();
            return nextGeneration;
        }
        const auto* pose = Lookup(key);
        return pose ? pose->Hit.Generation() : 0;
    }

    std::uint8_t Actors::ConfirmDeath(Identity key) noexcept
    {
        const auto victim = Generation(key);
        for (auto& wound : wounds)
            if (wound.Key == key)
                wound = {};
        // A wave is assigned once, when the host first sees a live character.
        // Reusing its brain or its spawn must not replay the previous wound.
        do
            nextGeneration = (nextGeneration + 1) & 31;
        while (nextGeneration == victim);
        return victim;
    }

    bool Actors::Retire(Identity key, std::uint8_t generation) noexcept
    {
        const auto* current = Lookup(key);
        if (current && !current->Life && current->Health > 0 && current->Hit.Generation() != generation)
            return false;
        retired[nextRetired++ % retired.size()] = { key, generation };
        return true;
    }

    void Actors::Suspend() noexcept
    {
        if (!authority || suspended)
            return;
        suspended = true;
        for (auto& control : controls)
        {
            // Resume with the next magazine and hit baselines, without
            // firing a delayed burst or replaying a previous attack.
            control.Shots = {};
            control.Pending = false;
            control.Known = false;
            control.Missing = 0;
        }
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
        authority = 0;
        suspended = false;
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
        for (auto& victim : retired)
        {
            if (victim.Key == Identity{})
                continue;
            const auto* pose = Lookup(victim.Key);
            if (!pose || pose->Hit.Generation() != victim.Generation)
                victim = {};
        }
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
            if (pose.Life || pose.Health <= 0 || Find(pose.Key) || std::ranges::contains(retired, pose.Key, &Casualty::Key))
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
        if (!host)
        {
            // Player samples expire before the session times out. Releasing
            // the brains here would create a second, independent mission.
            Suspend();
            return;
        }
        if (!host->Ready || host->Level != world.Level || host->Unit != world.Unit)
        {
            if (authority)
                Restore();
            return;
        }
        if (!authority)
        {
            // Take ownership on the matching unit's state. The larger actor
            // datagrams can be delayed or lost even while state arrives.
            authority = network.GetParticipant(0);
            lastReceived = now;
            suspended = true;
        }
        const auto size = network.Receive(0, Stream::NPC, { reinterpret_cast<std::uint8_t*>(poses.data()), sizeof(poses) });
        const bool received = size && size <= sizeof(poses) && size % sizeof(Pose) == 0;
        if (received)
        {
            count = size / sizeof(Pose);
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
        if (!host->Playing || now - lastReceived > InputLifetime)
            Suspend();
        else if (received)
            suspended = false;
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
