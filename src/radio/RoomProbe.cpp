#include <multiplayer/radio/RoomProbe.hpp>

#include <foundry/black/Game.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::radio
{
    namespace
    {
        constexpr float Radius = 22.f; ///< Ignore distant scenery beyond the immediate room.
        /// Horizontal directions, then a cone above the listener. Never probe the floor.
        constexpr std::array<Vector, 9> Directions = {
            Vector{ 0.f, 0.f, 1.f }, { .9511f, 0.f, .309f }, { .5878f, 0.f, -.809f }, { -.5878f, 0.f, -.809f }, { -.9511f, 0.f, .309f }, { .36f, .933f, 0.f }, { -.36f, .933f, 0.f }, { 0.f, .933f, .36f }, { 0.f, .933f, -.36f }
        };
    }

    Space RoomProbe::Classify(const Distances& lengths) noexcept
    {
        const auto roof = std::ranges::count_if(lengths.Roof, [](float d)
        {
            return d > 0.f && d < Radius;
        });
        const auto walls = std::ranges::count_if(lengths.Walls, [](float d)
        {
            return d > 0.f && d < Radius;
        });
        if (roof >= 3 && walls >= 3)
        {
            auto sides = lengths.Walls;
            auto top = lengths.Roof;
            std::ranges::sort(sides);
            std::ranges::sort(top);
            return sides[2] < 6.f && top[2] < 5.f ? Space::Enclosed : Space::Hall;
        }
        return walls >= 3 || roof >= 2 ? Space::Sheltered : Space::Open;
    }

    void RoomProbe::Reset() noexcept
    {
        sampled = sector = next = 0;
        space = candidate = Space::Open;
    }

    Space RoomProbe::Measure(black::World& world, const Player& listener, std::uint64_t now)
    {
        const auto& eye = listener.View[3];
        const unsigned unit = (static_cast<unsigned>(listener.Level) << 8) | listener.Unit;
        const float distance = std::hypot(position[0] - eye[0], position[1] - eye[1], position[2] - eye[2]);
        if (unit != sector || distance > 6.f || (sampled && now - sampled > 3000))
        {
            Reset();
            sector = unit;
            position = eye;
        }
        if (!next)
        {
            if (sampled && now - sampled < (distance < .65f && candidate == space ? 1800u : 300u))
                return space;
            position = eye;
        }
        // Spread the first sweep over the jitter buffer, then at most one trace per sampling tick.
        const auto end = std::min<std::size_t>(next + (sampled ? 1u : 3u), Directions.size());
        while (next < end)
        {
            const auto& direction = Directions[next];
            Vector to{};
            for (unsigned axis = 0; axis < 3; ++axis)
                to[axis] = position[axis] + Radius * direction[axis];
            black::WorldHit hit{};
            float length = Radius;
            if (!ray.Clear(world, position, to, &hit) && hit.Fraction > 0.f && hit.Fraction < 1.f)
                length = Radius * hit.Fraction;
            if (next < distances.Walls.size())
                distances.Walls[next] = length;
            else
                distances.Roof[next - distances.Walls.size()] = length;
            ++next;
        }
        if (next == Directions.size())
        {
            const auto result = Classify(distances);
            if (!sampled || candidate == result)
                space = result;
            candidate = result;
            sampled = now;
            next = 0;
        }
        return space;
    }
}
