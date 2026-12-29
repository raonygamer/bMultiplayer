#include <multiplayer/campaign/Launch.hpp>

#include <foundry/black/ResourceKey.hpp>

#include <multiplayer/campaign/Shot.hpp>

#include <bit>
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

    bool Launch::Aim(const ViewFrame& view, protocol::Action action, std::uint64_t key, float speed, std::uint64_t trail, std::minstd_rand& random) noexcept
    {
        using black::ResourceKey;
        using protocol::Action;
        *this = {};
        Side = 3;
        const bool secondary = key == *ResourceKey::Encode("BG1_BNS");
        const bool rocket = key == *ResourceKey::Encode("BG1_RPG");
        Vector offset;
        float dispersion = 0.f;
        // Measured from BLACK's player launch matrices in the eye basis. The
        // independent server body has no first-person weapon bones.
        switch (action)
        {
        case Action::Throw:
            Type = Kind::Hand;
            offset = { .141f, .144f, .379f };
            dispersion = .03f;
            // USA 0x1E33C8 through 0x1E3403 scales the throw by elevation.
            speed = (view[2][1] + 1.f) * 12.f + 7.f;
            break;
        case Action::Launch:
            if (secondary)
                return false;
            Type = rocket ? Kind::Rocket : Kind::Launcher;
            if (rocket)
            {
                if (!trail)
                    return false;
                Effect = std::bit_cast<decltype(Effect)>(trail);
                offset = { -.108f, -.022f, .528f };
                dispersion = .003f;
            }
            else
                offset = { -.097f, -.095f, .901f };
            break;
        case Action::Secondary:
            if (!secondary)
                return false;
            Type = Kind::Launcher;
            offset = { -.115f, -.051f, .880f };
            break;
        default:
            return false;
        }
        Pellet aim;
        if (!Supports(key) || !(speed > 0 && speed <= 500.f) || !aim.Aim(view, dispersion, random))
            return false;
        Transform[3] = aim.Origin;
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            for (unsigned basis = 0; basis < 3; ++basis)
            {
                const auto lane = view[basis][axis];
                if (!(std::abs(lane) <= 1.001f))
                    return false;
                Transform[3][axis] += lane * offset[basis];
                Transform[basis][axis] = !basis && Type == Kind::Rocket ? -lane : lane;
            }
            Velocity[axis] = aim.Direction[axis] * speed;
        }
        if (Type == Kind::Hand)
            Velocity[1] += 1.f;
        return true;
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
