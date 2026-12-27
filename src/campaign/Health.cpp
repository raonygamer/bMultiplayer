#include <multiplayer/campaign/Health.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    void Health::Observe(std::uint32_t participant, unsigned difficulty, bool down) noexcept
    {
        if (!participant)
        {
            *this = {};
            return;
        }
        if (participant != owner || (fallen && !down))
        {
            // BLACK's health fraction setter at 0x13F10 chooses the pool by difficulty.
            owner = participant;
            maximum = difficulty < 2 ? 1200.f : 750.f;
            current = maximum;
        }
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

    bool Health::Treat(bool small) noexcept
    {
        if (!(current > 0 && current < maximum))
            return false;
        // Character::UseHealthPack applies the square root to the raised health fraction.
        current = maximum * std::sqrt(std::min(1.f, current / maximum + (small ? .25f : .5f)));
        return true;
    }
}
