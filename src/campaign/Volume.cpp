#include <multiplayer/campaign/Volume.hpp>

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

    bool Volume::Near(const Vector& start, const Vector& end) const noexcept
    {
        for (unsigned i = 0; i < 3; ++i)
        {
            const float limit = size[i] + .1f;
            const float a = Local(start, i);
            const float b = Local(end, i);
            if ((a < -limit && b < -limit) || (a > limit && b > limit))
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

    bool Volume::Observed(const Path& path, const Vector& start, const Vector& end) noexcept
    {
        if (path.First >= path.End || path.End - path.First > path.Points.size())
            return false;
        // Allow a fast step between two 30 Hz poses, including small transport
        // skew. Never bridge a teleport or search behind the last discontinuity.
        const auto close = [](const Vector& a, const Vector& b)
        {
            float distance = 0;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                const float step = a[axis] - b[axis];
                distance += step * step;
            }
            return distance <= 1.f;
        };
        for (auto next = path.End; next > path.First && path.End - next < 8; --next)
        {
            const auto& point = path.Points[(next - 1) % path.Points.size()];
            if (next != path.End && !Continuous(point, path.Points[next % path.Points.size()]))
                break;
            if (close(point, start) && close(point, end))
                return true;
        }
        return false;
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
