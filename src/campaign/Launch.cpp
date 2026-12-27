#include <multiplayer/campaign/Launch.hpp>

#include <foundry/black/ResourceKey.hpp>

#include <cmath>

namespace multiplayer::campaign
{
    bool Launch::Supports(std::uint64_t key) const noexcept
    {
        using black::ResourceKey;
        switch (Type)
        {
        case Kind::Rocket:
            return key == *ResourceKey::Encode("BG1_RPG");
        case Kind::Launcher:
            return key == *ResourceKey::Encode("BG1_GRL") || key == *ResourceKey::Encode("BG1_BNS");
        case Kind::Hand:
            return key != *ResourceKey::Encode("BG1_BNS");
        }
        return false;
    }

    bool Launch::Matches(const Player& shooter, std::uint8_t actor) const noexcept
    {
        if (Type > Kind::Hand || Age > 400 || actor >= Capacity || !shooter.Ready || !shooter.InMission ||
            (Side != 3 && (actor || Side > 1)) || (Side == 3 && (shooter.Down || shooter.Joining)) ||
            (Type == Kind::Hand && (Effect[0] > 255 || Effect[1])) || (Type == Kind::Launcher && (Effect[0] || Effect[1])) ||
            Transform[0][3] != 0 || Transform[1][3] != 0 || Transform[2][3] != 0 || Transform[3][3] != 1 || Velocity[3] != 0)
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
        if (Side != 3)
            return true;
        // A held projectile originates at the player, never at its intended impact.
        const float limit = Type == Kind::Hand ? 80.f : 500.f;
        const auto speed = std::hypot(Velocity[0], Velocity[1], Velocity[2]);
        return distance < 16 && speed <= limit;
    }
}
