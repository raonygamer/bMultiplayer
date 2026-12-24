#include <multiplayer/campaign/Projectiles.hpp>

#include <foundry/GAllocator.hpp>

#include <algorithm>
#include <bit>
#include <utility>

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

        if (!Character::QueueBlast || !ProjectilePool::DetonateGrenade || !ProjectilePool::RemoveRocket || !ProjectilePool::Current || !ProjectilePool::FireGrenade || !ProjectilePool::ThrowGrenade || !ProjectilePool::FireRocket || !Projectile::LaunchRocket)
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
        hooks.HookFunction(ProjectilePool::DetonateGrenade, [this](auto& original, GPointer<ProjectilePool> pool, GPointer<Projectile> grenade)
        {
            const auto previous = std::exchange(exploding, Retire(pool, grenade, false));
            original(pool, grenade);
            exploding = previous;
        });
        reporting = hooks.HookFunction(Projectile::UpdateRocket, [this](auto& original, GPointer<Projectile> rocket, float delta)
        {
            if (Advance(rocket, delta))
                original(rocket, delta);
        });
        hooks.HookFunction(ProjectilePool::RemoveRocket, [this](auto& original, GPointer<ProjectilePool> pool, GPointer<Projectile> rocket, unsigned detonate, unsigned effect)
        {
            if (!Resolve(pool, rocket, detonate, effect))
                return;
            const auto previous = std::exchange(exploding, Retire(pool, rocket, true));
            original(pool, rocket, detonate, effect);
            exploding = previous;
        });
        hooks.HookFunction(Character::QueueBlast, [this](auto& original, GPointer<Character> body, unsigned first, unsigned second, float power, Velocity origin, unsigned radius, unsigned side, unsigned kind)
        {
            // 0x1C8327 keeps the first source unless a stronger hit arrives
            // before 0x1CE80F applies the accumulated damage.
            if (body && body->Type != Character::Player && body->Brain && body->Brain->Index < blasts.size() && (!body->Explosion.Active || power > body->Explosion.Power))
                blasts[body->Brain->Index] = side == ProjectilePool::Ally ? exploding : Owner{};
            original(body, first, second, power, origin, radius, side, kind);
        });
        hooks.HookFunction(Projectile::LaunchRocket, [this](auto& original, GPointer<Projectile> rocket, Velocity velocity, unsigned flags)
        {
            // The side controls friendly fire. The launch flag moves the origin
            // of the AI's first collision test forward by five metres.
            original(rocket, velocity, playerRocket ? flags & ~255u : flags);
        });
        return true;
    }

    Projectiles::Owner Projectiles::Retire(GPointer<ProjectilePool> pool, GPointer<Projectile> projectile, bool rocket) noexcept
    {
        if (!pool || pool != *ProjectilePool::Current || !projectile)
            return {};
        const auto first = GPointer<Projectile>::Of(rocket ? pool->RocketPool.data() : pool->GrenadePool.data());
        const auto offset = projectile.GetAddress() - first.GetAddress();
        const auto index = offset / sizeof(Projectile);
        const auto owners = rocket ? std::span<Owner>(rockets) : std::span<Owner>(grenades);
        if (index >= owners.size() || offset % sizeof(Projectile))
            return {};
        return std::exchange(owners[index], Owner{});
    }

    std::uint8_t Projectiles::GetThrower(const Character& victim) const noexcept
    {
        if (victim.Type == Character::Player || !victim.Brain || victim.Brain->Index >= blasts.size() || !victim.Explosion.Active || victim.Explosion.Side != ProjectilePool::Ally)
            return Unassigned;
        const auto& owner = blasts[victim.Brain->Index];
        if (!owner.Participant || owner.Participant != network.GetParticipant(owner.Slot) || network.GetRoom().Mode != Role::Host)
            return Unassigned;
        const auto* player = network.GetPlayer(owner.Slot);
        return player && player->Ready && player->Load == owner.Load ? owner.Slot : Unassigned;
    }

    bool Projectiles::Capture(Launch::Kind kind, unsigned side, GPointer<ProjectilePool> pool, GPointer<const ProjectilePool::Transform> matrix, GPointer<const Vector4> velocity, std::uint64_t effect)
    {
        const auto room = network.GetRoom();
        if (room.Local >= Capacity || !pool || !matrix || !velocity || pool != *ProjectilePool::Current)
            return true;
        // All three allocators choose the first inactive slot (0x1DCE73,
        // 0x1DD013 and 0x1E35F6). Local and AI launches clear any old owner.
        const bool rocket = kind == Launch::Kind::Rocket;
        const auto used = rocket ? std::span<const std::uint8_t>(pool->Rockets) : std::span<const std::uint8_t>(pool->Grenades);
        const auto free = std::ranges::find(used, 0);
        if (free != used.end())
        {
            const auto owners = rocket ? std::span<Owner>(rockets) : std::span<Owner>(grenades);
            const auto index = free - used.begin();
            owners[index] = launching;
            if (rocket)
            {
                flights[index] = {};
                if (reporting && replay && replay->ID() >> 32 == network.GetParticipant(replay->Actor()))
                    flights[index] = RocketFlight(replay->Actor(), replay->ID());
            }
        }
        if (replay)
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
        if (free != used.end())
        {
            Launch shot{ kind, static_cast<std::uint8_t>(side), 0, std::bit_cast<Identity>(effect), *matrix, *velocity };
            // BLACK's packed operations also scale the unused fourth lane.
            // Only the spatial lanes describe the trajectory.
            for (unsigned i = 0; i < 4; ++i)
                shot.Transform[i][3] = i == 3 ? 1.f : 0.f;
            shot.Velocity[3] = 0;
            Event event(Operation::Projectile);
            if (rocket && reporting)
            {
                const auto* host = network.GetPlayer(0);
                if (host && (host->Stance & Player::ImpactReports))
                {
                    const auto id = (std::uint64_t{ network.GetParticipant(room.Local) } << 32) | ++sequence;
                    flights[free - used.begin()] = RocketFlight(room.Local, id);
                    protocol::Write(event.Data, 10, id);
                }
            }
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
        const auto used = shot.Type == Launch::Kind::Rocket ? std::span<const std::uint8_t>(pool->Rockets) : std::span<const std::uint8_t>(pool->Grenades);
        if (std::ranges::find(used, 0) == used.end())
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
        if (event.Actor() && shot.Side == ProjectilePool::Player && network.GetRoom().Mode == Role::Host)
            launching = { network.GetParticipant(event.Actor()), event.Actor(), shooter->Load };
        replay = &event;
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
        replay = nullptr;
        launching = {};
        return true;
    }
}
