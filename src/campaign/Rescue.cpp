#include <multiplayer/campaign/Rescue.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    bool Rescue::InReach(const Player& body, const Player& helper) noexcept
    {
        if (!body.Down || helper.Down || !body.Ready || !helper.Ready || !helper.Playing || helper.Joining || body.Level != helper.Level || body.Unit != helper.Unit)
            return false;
        const float x = helper.Feet[0] - body.Feet[0];
        const float z = helper.Feet[2] - body.Feet[2];
        return x * x + z * z <= 2.4f * 2.4f && std::abs(helper.Feet[1] - body.Feet[1]) <= 2.2f;
    }

    bool Rescue::Step(std::uint32_t participant, std::uint64_t now) noexcept
    {
        if (!participant || partner != participant || now - last > Freshness)
        {
            partner = participant;
            started = now;
        }
        last = now;
        return partner && last - started >= Duration;
    }

    float Rescue::Progress() const noexcept
    {
        return std::min(1.f, static_cast<float>(last - started) / Duration);
    }
}
