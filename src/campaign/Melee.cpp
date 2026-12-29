#include <multiplayer/campaign/Melee.hpp>

#include <foundry/black/Game.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace multiplayer::campaign
{
    std::optional<Vector> Melee::Contact(const Vector& origin, const Vector& forward, const Vector& feet, float diameter, float height) noexcept
    {
        // BLACK queries a sphere half a metre along the player's sight line
        // with that same radius at 0x1E2DAE through 0x1E2E54 (USA).
        constexpr float Reach = .5f;
        if (!(diameter > 0 && diameter <= 2.f && height > 0 && height <= 3.f))
            return {};
        for (unsigned i = 0; i < 3; ++i)
            if (!std::isfinite(origin[i]) || !std::isfinite(forward[i]) || !std::isfinite(feet[i]))
                return {};
        const float radius = std::min(diameter, height) * .5f;
        const auto centre = origin[1] + Reach * forward[1];
        const auto bottom = feet[1] + radius;
        Vector contact = feet;
        contact[1] = std::clamp(centre, bottom, bottom + (height - 2 * radius));
        float distance = 0, ahead = 0, size = 0;
        for (unsigned i = 0; i < 3; ++i)
        {
            const auto offset = contact[i] - origin[i];
            const auto delta = offset - Reach * forward[i];
            size += forward[i] * forward[i];
            ahead += offset * forward[i];
            distance += delta * delta;
        }
        if (!(size > .99f && size < 1.01f && ahead > 0 && distance <= (radius + Reach) * (radius + Reach)))
            return {};
        // Test the exposed surface of the capsule. Continuing to its axis can
        // put the end of the segment inside the scenery behind the victim.
        if (distance > radius * radius)
        {
            const float scale = radius / std::sqrt(distance);
            for (unsigned i = 0; i < 3; ++i)
                contact[i] += (origin[i] + Reach * forward[i] - contact[i]) * scale;
        }
        return contact;
    }

    black::Character* Melee::Select(black::World& world, Sightline& sight, const Actors& actors, const API& party, std::uint8_t slot, const Vector& origin, const Vector& forward)
    {
        using namespace black;
        Character* nearest = nullptr;
        float best = std::numeric_limits<float>::max();
        const auto consider = [&](Character* body, bool allowed)
        {
            if (!body || body->LifeState != Character::Alive || !(body->Health > 0))
                return;
            const auto& feet = body->Position;
            const auto hit = Contact(origin, forward, { feet[0], feet[1], feet[2] }, body->Diameter, body->Height);
            if (!hit)
                return;
            float square = 0;
            for (unsigned i = 0; i < 3; ++i)
            {
                const auto delta = (*hit)[i] - origin[i];
                square += delta * delta;
            }
            if (square < best && sight.Clear(world, origin, *hit))
            {
                best = square;
                nearest = allowed ? body : nullptr;
            }
        };
        const auto room = party.GetRoom();
        for (std::uint8_t i = 0; i < room.RouteLimit(); ++i)
        {
            const auto* peer = party.GetPlayer(i);
            if (i == slot || !peer || !peer->Ready || peer->Down || peer->Joining || peer->Unit != world.Unit)
                continue;
            consider(i ? actors.Partner(i) : &world.Local, actors.FriendlyFire());
        }
        if (const auto* ai = AIManager::Get())
            for (const auto& brain : ai->Brains)
                if (brain.IsRunning() && !brain.Remove && !IsPartner(brain.Body->Object.Key))
                    consider(brain.Body.Get(), Actors::IsEnemy(*brain.Body));
        return nearest;
    }
}
