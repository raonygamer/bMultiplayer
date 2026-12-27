#include <multiplayer/campaign/Projectiles.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <multiplayer/campaign/Combat.hpp>

#include <algorithm>
#include <bit>
#include <utility>

namespace multiplayer::campaign
{
    using namespace black;

    Projectiles::Projectiles(API& service, Events& channel, Actors& population, Combat& combat) :
        network(service),
        events(channel),
        actors(population),
        shots(combat)
    {
    }

    template <typename Remove>
    void Projectiles::Retire(foundry::GPointer<black::ProjectilePool> pool, foundry::GPointer<black::Projectile> projectile, bool rocket, unsigned detonate, unsigned effect, Remove remove)
    {
        auto* entry = Find(pool, projectile, rocket);
        if (entry && entry->Path.Active() && !Resolve(entry->Path, *projectile, rocket, detonate, effect))
            return;
        const auto previous = std::exchange(exploding, entry ? entry->Shooter : Owner{});
        if (entry)
            *entry = {};
        remove(detonate, effect);
        exploding = previous;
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
        grenadeUpdates = hooks.HookFunction(Projectile::UpdateGrenade, [this](auto& original, GPointer<Projectile> grenade, float delta)
        {
            if (Advance(grenade, delta, false))
                original(grenade, delta);
        });
        hooks.HookFunction(ProjectilePool::DetonateGrenade, [this](auto& original, GPointer<ProjectilePool> pool, GPointer<Projectile> grenade)
        {
            Retire(pool, grenade, false, 1, 0, [&](unsigned, unsigned)
            {
                original(pool, grenade);
            });
        });
        rocketUpdates = hooks.HookFunction(Projectile::UpdateRocket, [this](auto& original, GPointer<Projectile> rocket, float delta)
        {
            if (Advance(rocket, delta, true))
                original(rocket, delta);
        });
        hooks.HookFunction(ProjectilePool::RemoveRocket, [this](auto& original, GPointer<ProjectilePool> pool, GPointer<Projectile> rocket, unsigned detonate, unsigned effect)
        {
            Retire(pool, rocket, true, detonate, effect, [&](unsigned blast, unsigned alternate)
            {
                original(pool, rocket, blast, alternate);
            });
        });
        hooks.HookFunction(Character::QueueBlast, [this](auto& original, GPointer<Character> body, unsigned first, unsigned second, float power, Velocity origin, unsigned radius, unsigned side, unsigned kind)
        {
            // Scale only the individual contribution. At 0x1C834D BLACK adds
            // simultaneous hits together, including blasts from scenery.
            if (body && body->Type == Character::Player)
            {
                if (side == ProjectilePool::Ally && exploding.Participant)
                {
                    if (!actors.FriendlyFire() || network.GetParticipant(exploding.Slot) != exploding.Participant)
                        return;
                    side = ProjectilePool::Player;
                }
                else if (side == ProjectilePool::Enemy && exploding.Hostile)
                    power *= actors.EnemyDamage();
            }
            else if (body && IsPartner(body->Object.Key) && network.GetRoom().Mode == Role::Host)
            {
                const auto* thrower = exploding.Participant ? network.GetPlayer(exploding.Slot) : nullptr;
                const bool current = thrower && thrower->Ready && thrower->Load == exploding.Load &&
                                     exploding.Participant == network.GetParticipant(exploding.Slot);
                if (!HitsGuest(PartnerSlot(body->Object.Key), side, exploding.Slot, current, actors.FriendlyFire()))
                    return;
                if (side == ProjectilePool::Enemy && exploding.Hostile)
                    power *= actors.EnemyDamage();
            }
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

    Projectiles::Entry* Projectiles::Find(GPointer<ProjectilePool> pool, GPointer<Projectile> projectile, bool rocket) noexcept
    {
        if (!pool || pool != *ProjectilePool::Current || !projectile)
            return nullptr;
        const auto first = GPointer<Projectile>::Of(rocket ? pool->RocketPool.data() : pool->GrenadePool.data());
        const auto offset = projectile.GetAddress() - first.GetAddress();
        const auto index = offset / sizeof(Projectile);
        const auto entries = rocket ? std::span<Entry>(rockets) : std::span<Entry>(grenades);
        if (index >= entries.size() || offset % sizeof(Projectile))
            return nullptr;
        return &entries[index];
    }

    bool Projectiles::HitsGuest(std::uint8_t slot, unsigned side, std::uint8_t owner, bool current, bool friendly) noexcept
    {
        if (!slot || slot >= Capacity)
            return false;
        switch (side)
        {
        case ProjectilePool::Player:
            return friendly;
        case ProjectilePool::Ally:
            // A relayed guest projectile travels as an ally. Self damage survives friendly fire being off.
            return owner && owner < Capacity && current && (owner == slot || friendly);
        case ProjectilePool::Enemy:
        case 2: // Scenery.
            return true;
        default:
            return false;
        }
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
        Entry* entry = nullptr;
        if (free != used.end())
        {
            const auto index = free - used.begin();
            entry = rocket ? &rockets[index] : &grenades[index];
            entry->Shooter = launching;
            entry->Shooter.Hostile = side == ProjectilePool::Enemy;
            entry->Path = {};
            if ((rocket ? rocketUpdates : grenadeUpdates) && replay && (replay->ID() >> 32) == network.GetParticipant(replay->Actor()))
                entry->Path = Flight(replay->Actor(), replay->ID());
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
        if (!room.HasGuests())
            return true;
        if (entry)
        {
            Launch shot{ kind, static_cast<std::uint8_t>(side), 0, std::bit_cast<Identity>(effect), *matrix, *velocity };
            // BLACK's packed operations also scale the unused fourth lane.
            // Only the spatial lanes describe the trajectory.
            for (unsigned i = 0; i < 4; ++i)
                shot.Transform[i][3] = i == 3 ? 1.f : 0.f;
            shot.Velocity[3] = 0;
            Event event(Operation::Projectile);
            if (rocket ? rocketUpdates : grenadeReports)
            {
                const auto* host = network.GetSample(0);
                if (host && (host->Stance & Player::ImpactReports))
                {
                    const auto id = (std::uint64_t{ network.GetParticipant(room.Local) } << 32) | ++sequence;
                    entry->Path = Flight(room.Local, id);
                    protocol::Write(event.Data, 10, id);
                }
            }
            protocol::Write(event.Data, Event::Short, shot);
            events.Post(event);
        }
        return true;
    }

    bool Projectiles::Apply(const Event& event, const Player& local, Armory& supplies, std::uint64_t now)
    {
        const auto slot = event.Actor();
        const auto shot = protocol::Read<Launch>(event.Data, Event::Short);
        // The dedicated route carries native enemy launches without owning a player seat.
        const auto* shooter = shot.Side == ProjectilePool::Player ? network.GetPlayer(slot) : network.GetSample(slot);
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
        if (network.GetRoom().Mode == Role::Host)
        {
            if (!slot || slot >= Capacity || network.GetSampleAge(slot) > 500 || !shooter->Weapon)
                return false;
            const auto* db = WeaponDatabase::Get();
            const auto weapon = shooter->Weapon - 1u;
            const auto* entry = db ? db->Definition(weapon) : nullptr;
            const bool tracked = shot.Type == Launch::Kind::Rocket ? rocketUpdates : grenadeReports;
            if (!entry || !shot.Supports(entry->Name) || (tracked && !event.ID()) ||
                !windows[slot].Accept(network.GetParticipant(slot), now, 450, event.ID()))
                return false;
            constexpr std::uint8_t Hand = 7;
            if (shot.Type == Launch::Kind::Hand)
            {
                if (!supplies.Deposit(slot, { ItemKind::Ammo, Hand, 1 }, true))
                    return false;
            }
            else if (entry->Name == *ResourceKey::Encode("BG1_BNS"))
            {
                if (!supplies.FireSecondary(slot, weapon))
                    return false;
            }
            else if (!supplies.Fire(slot, weapon, false))
                return false;
        }
        arguments->Transform = shot.Transform;
        arguments->Velocity = shot.Velocity;
        const auto frame = GPointer<const ProjectilePool::Transform>::Of(&arguments->Transform);
        const auto velocity = GPointer<const Vector4>::Of(&arguments->Velocity);
        const auto side = shot.Side == ProjectilePool::Player ? ProjectilePool::Ally : shot.Side;
        if (shot.Side == ProjectilePool::Player)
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
        // The native projectile pool spawns ordnance without firing a weapon.
        // Only the player's launch needs a partner report. AI uses its own gun.
        if (shot.Side == ProjectilePool::Player && shot.Type != Launch::Kind::Hand)
            shots.ReportLaunch(event.Actor(), shot.Type, GPointer<const Vector4>::Of(&arguments->Transform[3]));
        return true;
    }
}
