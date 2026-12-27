#include <multiplayer/campaign/Shot.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    bool FireCadence::Accept(std::uint64_t now, float interval) noexcept
    {
        if (!std::isfinite(interval) || interval < 0)
            return false;
        const double period = std::max(20., 1000. * interval);
        const double time = static_cast<double>(now);
        if (next > time + std::min(period, 120.) + 1.)
            return false;
        next = std::max(time, next) + period;
        return true;
    }

    bool Shot::Matches(std::size_t length, const Player& player, const Player& local) const noexcept
    {
        if (!Count || Count > Pellets.size() || length != offsetof(Shot, Pellets) + sizeof(Pellet) * Count ||
            !player.Ready || !player.InMission || player.Joining || player.Down || player.Weapon != Type + 1 || player.Level != Level || local.Level != Level || player.Unit != local.Unit ||
            Load != player.Load || Target != local.Load || (Flags & ~3) ||
            !(Range > 0 && Range <= 4000 && Speed > 0 && Speed <= 2000))
            return false;
        for (unsigned i = 0; i < Count; ++i)
        {
            const auto& pellet = Pellets[i];
            float distance = 0, lengthSquared = 0;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                const float diff = pellet.Origin[axis] - player.Feet[axis];
                distance += diff * diff;
                lengthSquared += pellet.Direction[axis] * pellet.Direction[axis];
            }
            if (!(distance < 36 && std::abs(lengthSquared - 1) < .1f))
                return false;
        }
        return true;
    }
}
