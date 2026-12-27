#include <multiplayer/campaign/Shot.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    bool FireCadence::Accept(std::uint32_t participant, std::uint64_t now, float interval) noexcept
    {
        if (!participant || !std::isfinite(interval) || interval < 0)
            return false;
        if (owner != participant)
        {
            owner = participant;
            next = 0;
        }
        const double period = std::max(20., 1000. * interval);
        const double time = static_cast<double>(now);
        if (next > time + std::min(period, 120.) + 1.)
            return false;
        next = std::max(time, next) + period;
        return true;
    }

    void Shot::SetBallistics(unsigned pool, unsigned mode, float range, bool suppressed) noexcept
    {
        Speed = pool == 6 ? 288.f : 144.f;
        Range = std::min(Range, range);
        Flags = (Flags & 2) | suppressed;
        Mode = (Mode & 1) | (mode == 4 ? 2 : 0);
    }

    bool Shot::Matches(std::size_t length, const Player& player, const Player& local) const noexcept
    {
        if (!Count || Count > Pellets.size() || length != offsetof(Shot, Pellets) + sizeof(Pellet) * Count ||
            !player.Ready || !player.InMission || player.Joining || player.Down || player.Weapon != Type + 1 || player.Level != Level || local.Level != Level || player.Unit != local.Unit ||
            Load != player.Load || Target != local.Load || (Flags & ~3) || (Mode & ~3) ||
            !(Range > 0 && Range <= 4000 && Speed > 0 && Speed <= 2000))
            return false;
        for (unsigned i = 0; i < Count; ++i)
        {
            const auto& pellet = Pellets[i];
            float distance = 0, lengthSquared = 0, separation = 0, alignment = 0;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                const float diff = pellet.Origin[axis] - player.Feet[axis];
                distance += diff * diff;
                const float offset = pellet.Origin[axis] - Pellets.front().Origin[axis];
                separation += offset * offset;
                alignment += pellet.Direction[axis] * Pellets.front().Direction[axis];
                lengthSquared += pellet.Direction[axis] * pellet.Direction[axis];
            }
            // One trigger pull starts at one muzzle. The native cone cannot split into unrelated rays.
            if (!(distance < 16 && separation <= .01f && alignment > .75f && std::abs(lengthSquared - 1) < .1f &&
                  std::isfinite(pellet.Origin[3]) && std::isfinite(pellet.Direction[3])))
                return false;
        }
        return true;
    }
}
