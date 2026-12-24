#include <multiplayer/campaign/Launch.hpp>

#include <cmath>

namespace multiplayer::campaign
{
    bool Launch::Matches(const Player& shooter, std::uint8_t actor) const noexcept
    {
        if (Type > Kind::Hand || Age > 400 || actor >= Capacity || !shooter.Ready || !shooter.InMission ||
            (Side != 3 && (actor || Side > 1)) || (Type == Kind::Hand && Effect[0] > 255))
            return false;
        float distance = 0;
        for (unsigned axis = 0; axis < 4; ++axis)
        {
            for (unsigned i = 0; i < 3; ++i)
                if (!(std::abs(Transform[i][axis]) <= 8))
                    return false;
            if (!(std::abs(Transform[3][axis]) < 32768 && std::abs(Velocity[axis]) < 2000))
                return false;
            if (axis < 3)
            {
                const float delta = Transform[3][axis] - shooter.Feet[axis];
                distance += delta * delta;
            }
        }
        return Side != 3 || distance < 64;
    }
}
