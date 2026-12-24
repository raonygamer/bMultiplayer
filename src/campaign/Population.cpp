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
        if (!size)
            return;
        const Bytes data(reinterpret_cast<const std::uint8_t*>(snapshot.data()), size * sizeof(Pose));
        const auto room = network.GetRoom();
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
            if (room.Members & (1 << slot))
                network.Send(slot, Stream::NPC, data);
    }

    void Actors::Receive(black::World& world, std::uint64_t now)
    {
        auto* host = network.GetPlayer(0);
        if (!host || !host->Ready || host->Level != world.Level || host->Unit != world.Unit)
        {
            count = 0;
            return;
        }
        const auto size = network.Receive(0, Stream::NPC, { reinterpret_cast<std::uint8_t*>(poses.data()), sizeof(poses) });
        if (size && size <= sizeof(poses) && size % sizeof(Pose) == 0)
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
        }
        else if (now - lastReceived > 1500)
            count = 0;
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
