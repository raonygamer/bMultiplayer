#include <multiplayer/campaign/Volume.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    Volume::Volume(const std::array<std::array<float, 4>, 4>& inverse, const Vector& half) noexcept :
        transform(inverse),
        size(half)
    {
        if (size[1] < size[thin])
            thin = 1;
        if (size[2] < size[thin])
            thin = 2;
    }

    float Volume::Local(const Vector& point, unsigned axis) const noexcept
    {
        return transform[3][axis] + transform[0][axis] * point[0] + transform[1][axis] * point[1] + transform[2][axis] * point[2];
    }

    bool Volume::Crosses(const Vector& start, const Vector& end, const Vector& minimum, float height, bool pointOnly) const noexcept
    {
        if (!(height > 0.f && height <= 4.f))
            return false;
        float enter = 0.f;
        float leave = 1.f;
        for (unsigned i = 0; i < 3; ++i)
        {
            const float lift = i == 1 ? height * .5f : 0.f;
            const float b = Local(end, i) + lift;
            const float a = pointOnly ? b : Local(start, i) + lift;
            if (!std::isfinite(a) || !std::isfinite(b) || !(minimum[i] <= size[i]))
                return false;
            if ((a < minimum[i] && b < minimum[i]) || (a > size[i] && b > size[i]))
                return false;
            if (a == b)
                continue;
            const float near = ((a < b ? minimum[i] : size[i]) - a) / (b - a);
            const float far = ((a < b ? size[i] : minimum[i]) - a) / (b - a);
            enter = std::max(enter, near);
            leave = std::min(leave, far);
            if (leave < enter)
                return false;
        }
        return true;
    }

    int Volume::Direction(const Vector& start, const Vector& end) const noexcept
    {
        const float step = Local(end, thin) - Local(start, thin);
        if (std::abs(step) <= .001f)
            return 0;
        return step > 0 ? 1 : -1;
    }

    bool Volume::Returned(const Vector& feet, int direction) const noexcept
    {
        if (!direction)
            return false;
        for (unsigned i = 0; i < 3; ++i)
        {
            const float offset = Local(feet, i);
            if (i == thin)
            {
                // A turn in the route farther on can cross the same infinite plane.
                const float back = -direction * offset - size[i];
                if (back < 0 || back > 6)
                    return false;
            }
            else if (std::abs(offset) > size[i] + 1.5f)
                return false;
        }
        return true;
    }

    bool Volume::Continuous(const Vector& start, const Vector& end) noexcept
    {
        float distance = 0;
        for (unsigned i = 0; i < 3; ++i)
        {
            const auto step = end[i] - start[i];
            distance += step * step;
        }
        return distance <= 9;
    }

    bool Volume::Together(const Player& leader, const Player& member) noexcept
    {
        if (!leader.Ready || leader.Down || !leader.NextActive || !member.Ready || member.Down || member.Joining ||
            leader.Level != member.Level || leader.Unit != member.Unit || !member.NextActive ||
            leader.Waiting != leader.Unit + 1 || member.Waiting != leader.Waiting)
            return false;
        const auto x = leader.Feet[0] - member.Feet[0];
        const auto y = leader.Feet[1] - member.Feet[1];
        const auto z = leader.Feet[2] - member.Feet[2];
        // The outer rally circle is 2.25 m. Allow a small step while BLACK settles the feet.
        return x * x + z * z <= 2.5f * 2.5f && std::abs(y) <= 1.f;
    }

    bool Volume::Continues(const Path& path, std::uint64_t next) noexcept
    {
        if (next <= path.First || next > path.End || path.End - path.First > path.Points.size())
            return false;
        for (; next < path.End; ++next)
            if (!Continuous(path.Points[(next - 1) % path.Points.size()], path.Points[next % path.Points.size()]))
                return false;
        return true;
    }
}
