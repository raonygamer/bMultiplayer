#include <multiplayer/campaign/Projectiles.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        constexpr std::array<std::uint8_t, 1> GrenadeFormat{ 1 }; ///< Host accepts tagged grenade launches.

        /// @param projectile Native object immediately before the explosion.
        /// @param hit Contact to use instead of the last local simulation step.
        /// @param rocket Only the rocket blast reads its own ray direction (0x1E3554).
        void Place(Projectile& projectile, const ProjectileContact& hit, bool rocket) noexcept
        {
            std::ranges::copy(hit.Position, projectile.Position.begin());
            if (rocket)
            {
                std::ranges::copy(hit.Direction, projectile.ImpactDirection.begin());
                projectile.ImpactDirection[3] = 0;
            }
        }
    }

    void Projectiles::Prepare(Player& local)
    {
        if (rocketUpdates || grenadeUpdates)
            local.Stance |= Player::ImpactReports;
        const auto host = network.GetParticipant(0);
        if (participant != host || load != local.Load)
        {
            participant = host;
            load = local.Load;
            grenades.fill({});
            rockets.fill({});
            blasts.fill({});
            grenadeReports = false;
        }
        if (!host || !grenadeUpdates || grenadeReports)
            return;
        if (network.GetRoom().Mode == Role::Host)
            grenadeReports = network.Publish(protocol::GrenadeChannel, GrenadeFormat);
        else
            grenadeReports = std::ranges::equal(network.GetValue(protocol::GrenadeChannel), GrenadeFormat);
    }

    void Projectiles::Confirm(const Event& event)
    {
        if (network.GetRoom().Mode != Role::Guest)
            return;
        for (const auto entries : { std::span<Entry>(rockets), std::span<Entry>(grenades) })
            for (auto& entry : entries)
                if (entry.Path.Confirm(event))
                    return;
    }

    bool Projectiles::Advance(GPointer<Projectile> projectile, float delta, bool rocket)
    {
        if (network.GetRoom().Mode != Role::Guest)
            return true;
        const auto pool = *ProjectilePool::Current;
        auto* entry = Find(pool, projectile, rocket);
        if (!entry || !entry->Path.Active())
            return true;
        auto& path = entry->Path;
        switch (path.Update(projectile->Position, projectile->Velocity, delta))
        {
        case Flight::Step::Advance:
            return true;
        case Flight::Step::Hold:
            // Both collision routines can move once after asking to retire the
            // projectile (0x1E439C, 0x1E4A17). Hold it at first contact.
            Place(*projectile, path.Result(), rocket);
            return false;
        case Flight::Step::Finish: {
            const auto hit = path.Result();
            path = {};
            Place(*projectile, hit, rocket);
            if (rocket)
                ProjectilePool::RemoveRocket(pool, projectile, hit.Detonate, hit.Alternate);
            else
                ProjectilePool::DetonateGrenade(pool, projectile);
            return false;
        }
        }
        return true;
    }

    bool Projectiles::Resolve(Flight& path, Projectile& projectile, bool rocket, unsigned& detonate, unsigned& effect)
    {
        ProjectileContact hit;
        std::copy_n(projectile.Position.begin(), 3, hit.Position.begin());
        if (rocket)
            std::copy_n(projectile.ImpactDirection.begin(), 3, hit.Direction.begin());
        hit.Detonate = (detonate & 255) != 0;
        hit.Alternate = (effect & 255) != 0;
        const auto room = network.GetRoom();
        if (room.Mode == Role::Host)
            events.Post(path.Report(hit));
        else if (room.Mode == Role::Guest)
        {
            if (!path.Stop(hit))
                return false;
            const auto& result = path.Result();
            Place(projectile, result, rocket);
            detonate = result.Detonate;
            effect = result.Alternate;
        }
        return true;
    }
}
