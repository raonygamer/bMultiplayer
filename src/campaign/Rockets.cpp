#include <multiplayer/campaign/Projectiles.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// @param rocket Native object immediately before the explosion.
        /// @param hit Contact to use instead of the last local simulation step.
        void Place(Projectile& rocket, const RocketContact& hit) noexcept
        {
            std::ranges::copy(hit.Position, rocket.Position.begin());
            std::ranges::copy(hit.Direction, rocket.ImpactDirection.begin());
            rocket.ImpactDirection[3] = 0;
        }
    }

    void Projectiles::Prepare(Player& local)
    {
        if (reporting)
            local.Stance |= Player::ImpactReports;
        const auto host = network.GetParticipant(0);
        if (participant == host && load == local.Load)
            return;
        participant = host;
        load = local.Load;
        flights.fill({});
        grenades.fill({});
        rockets.fill({});
        blasts.fill({});
    }

    RocketFlight* Projectiles::Flight(GPointer<ProjectilePool> pool, GPointer<Projectile> rocket) noexcept
    {
        if (!pool || !rocket || pool != *ProjectilePool::Current)
            return nullptr;
        const auto offset = rocket.GetAddress() - GPointer<Projectile>::Of(pool->RocketPool.data()).GetAddress();
        if (offset >= sizeof(pool->RocketPool) || offset % sizeof(Projectile))
            return nullptr;
        auto& flight = flights[offset / sizeof(Projectile)];
        return flight.Active() ? &flight : nullptr;
    }

    void Projectiles::Confirm(const Event& event)
    {
        if (network.GetRoom().Mode != Role::Guest)
            return;
        for (auto& flight : flights)
            if (flight.Confirm(event))
                break;
    }

    bool Projectiles::Advance(GPointer<Projectile> rocket, float delta)
    {
        if (network.GetRoom().Mode != Role::Guest)
            return true;
        const auto pool = *ProjectilePool::Current;
        auto* flight = Flight(pool, rocket);
        if (!flight)
            return true;
        switch (flight->Update(rocket->Position, rocket->Velocity, delta))
        {
        case RocketFlight::Step::Advance:
            return true;
        case RocketFlight::Step::Hold:
            // The collision routine advances once after asking to retire the
            // rocket (0x1E439C). Keep the trail at the actual local contact.
            Place(*rocket, flight->Result());
            return false;
        case RocketFlight::Step::Finish: {
            const auto hit = flight->Result();
            *flight = {};
            Place(*rocket, hit);
            ProjectilePool::RemoveRocket(pool, rocket, hit.Detonate, hit.Alternate);
            return false;
        }
        }
        return true;
    }

    bool Projectiles::Resolve(GPointer<ProjectilePool> pool, GPointer<Projectile> rocket, unsigned& detonate, unsigned& effect)
    {
        auto* flight = Flight(pool, rocket);
        if (!flight)
            return true;
        RocketContact hit;
        std::copy_n(rocket->Position.begin(), 3, hit.Position.begin());
        std::copy_n(rocket->ImpactDirection.begin(), 3, hit.Direction.begin());
        hit.Detonate = (detonate & 255) != 0;
        hit.Alternate = (effect & 255) != 0;
        const auto room = network.GetRoom();
        if (room.Mode == Role::Host)
            events.Post(flight->Report(hit));
        else if (room.Mode == Role::Guest)
        {
            if (!flight->Stop(hit))
                return false;
            const auto& result = flight->Result();
            Place(*rocket, result);
            detonate = result.Detonate;
            effect = result.Alternate;
        }
        *flight = {};
        return true;
    }
}
