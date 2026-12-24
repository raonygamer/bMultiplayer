#include <multiplayer/campaign/Projectiles.hpp>

#include <foundry/GAllocator.hpp>

#include <algorithm>
#include <bit>

namespace multiplayer::campaign
{
    using namespace black;

    Projectiles::Projectiles(API& service, Events& channel, Actors& population) :
        network(service),
        events(channel),
        actors(population)
    {
    }

    bool Projectiles::Install(foundry::HookGroup& hooks)
    {
        using Frame = GPointer<const ProjectilePool::Transform>;
        using Velocity = GPointer<const Vector4>;

        if (!ProjectilePool::Current || !ProjectilePool::FireGrenade || !ProjectilePool::ThrowGrenade || !ProjectilePool::FireRocket || !Projectile::LaunchRocket)
            return false;
        hooks.HookFunction(ProjectilePool::FireGrenade, [this](auto& original, GPointer<ProjectilePool> pool, Frame matrix, Velocity velocity, unsigned side)
        {
            if (Capture(Launch::Kind::Launcher, side, pool, matrix, velocity, 0))
                original(pool, matrix, velocity, side);
        });
        hooks.HookFunction(ProjectilePool::ThrowGrenade, [this](auto& original, GPointer<ProjectilePool> pool, Frame matrix, Velocity velocity, unsigned side, unsigned flag)
        {
            if (Capture(Launch::Kind::Hand, side, pool, matrix, velocity, flag & 255))
                original(pool, matrix, velocity, side, flag);
        });
        hooks.HookFunction(ProjectilePool::FireRocket, [this](auto& original, GPointer<ProjectilePool> pool, unsigned side, Frame matrix, Velocity velocity, std::uint64_t trail)
        {
            if (Capture(Launch::Kind::Rocket, side, pool, matrix, velocity, trail))
                original(pool, side, matrix, velocity, trail);
        });
        hooks.HookFunction(Projectile::LaunchRocket, [this](auto& original, GPointer<Projectile> rocket, Velocity velocity, unsigned flags)
        {
            // The side controls friendly fire. The launch flag moves the origin
            // of the AI's first collision test forward by five metres.
            original(rocket, velocity, playerRocket ? flags & ~255u : flags);
        });
        return true;
    }

    bool Projectiles::Capture(Launch::Kind kind, unsigned side, GPointer<ProjectilePool> pool, GPointer<const ProjectilePool::Transform> matrix, GPointer<const Vector4> velocity, std::uint64_t effect)
    {
        const auto room = network.GetRoom();
        if (applying || room.Local >= Capacity || !pool || !matrix || !velocity || pool != *ProjectilePool::Current)
            return true;
        if (side != ProjectilePool::Player)
        {
            if (actors.IsFollowing())
                return false;
            if (room.Mode != Role::Host || side > ProjectilePool::Ally)
                return true;
        }
        if (room.Members == (1u << room.Local))
            return true;
        const auto used = kind == Launch::Kind::Rocket ? std::span<const std::uint8_t>(pool->Rockets) : std::span<const std::uint8_t>(pool->Grenades);
        if (std::ranges::contains(used, 0))
        {
            Launch shot{ kind, static_cast<std::uint8_t>(side), 0, std::bit_cast<Identity>(effect), *matrix, *velocity };
            // BLACK's packed operations also scale the unused fourth lane.
            // Only the spatial lanes describe the trajectory.
            for (unsigned i = 0; i < 4; ++i)
                shot.Transform[i][3] = i == 3 ? 1.f : 0.f;
            shot.Velocity[3] = 0;
            Event event(Operation::Projectile);
            protocol::Write(event.Data, Event::Short, shot);
            events.Post(event);
        }
        return true;
    }

    bool Projectiles::Apply(const Event& event, const Player& local)
    {
        const auto* shooter = network.GetPlayer(event.Actor());
        const auto shot = protocol::Read<Launch>(event.Data, Event::Short);
        const auto pool = *ProjectilePool::Current;
        if (!pool || !shooter || shooter->Unit != local.Unit || shooter->Level != local.Level || !shot.Matches(*shooter, event.Actor()))
            return false;
        if (!arguments)
        {
            const auto memory = foundry::GAllocator::Allocate(sizeof(Arguments) + 15);
            if (!memory)
                return false;
            arguments = GPointer<Arguments>((memory.GetAddress() + 15) & ~15u);
        }
        arguments->Transform = shot.Transform;
        arguments->Velocity = shot.Velocity;
        const auto frame = GPointer<const ProjectilePool::Transform>::Of(&arguments->Transform);
        const auto velocity = GPointer<const Vector4>::Of(&arguments->Velocity);
        const auto side = shot.Side == ProjectilePool::Player ? ProjectilePool::Ally : shot.Side;
        applying = true;
        switch (shot.Type)
        {
        case Launch::Kind::Launcher:
            ProjectilePool::FireGrenade(pool, frame, velocity, side);
            break;
        case Launch::Kind::Hand:
            ProjectilePool::ThrowGrenade(pool, frame, velocity, side, shot.Effect[0]);
            break;
        case Launch::Kind::Rocket:
            playerRocket = shot.Side == ProjectilePool::Player;
            ProjectilePool::FireRocket(pool, side, frame, velocity, std::bit_cast<std::uint64_t>(shot.Effect));
            playerRocket = false;
            break;
        }
        applying = false;
        return true;
    }
}
