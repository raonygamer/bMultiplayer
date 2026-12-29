#include <multiplayer/campaign/Health.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    void Health::Observe(std::uint32_t participant, unsigned difficulty, bool down, std::uint8_t respawnPercent) noexcept
    {
        if (!participant)
        {
            *this = {};
            return;
        }
        if (participant != owner)
        {
            owner = participant;
            maximum = AtPercent(difficulty, 100);
            current = maximum;
        }
        else if (fallen && !down)
            current = AtPercent(difficulty, respawnPercent);
        fallen = down;
        if (down)
            current = 0;
    }

    bool Health::Hurt(float damage) noexcept
    {
        if (!(current > 0 && damage > 0 && std::isfinite(damage)))
            return false;
        current = std::max(0.f, current - damage);
        return true;
    }
}
