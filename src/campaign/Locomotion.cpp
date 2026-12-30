#include <multiplayer/campaign/Locomotion.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::campaign
{
    Locomotion::Step Locomotion::Advance(const protocol::Controls& pad, float frames, float ceiling) noexcept
    {
        using protocol::Controls;
        if ((pad.Buttons & Controls::Menu) || !(std::abs(pad.Yaw) <= 180) ||
            !(std::abs(pad.Forward) <= 1) || !(std::abs(pad.Strafe) <= 1) ||
            !std::isfinite(frames) || frames <= 0.f)
        {
            *this = {};
            return {};
        }

        // BLACK normalizes the stick before applying the different axis weights
        // (0x1CC4DC through 0x1CC615). AimWanted alone does not change the gait.
        const bool crouched = pad.Buttons & Controls::Crouch;
        const float length = pad.Forward * pad.Forward + pad.Strafe * pad.Strafe;
        const float scale = length > 1.f ? 1.f / std::sqrt(length) : 1.f;
        const float side = pad.Strafe * scale * (crouched ? 1.f : 6.f);
        const float standing = pad.Forward < 0.f ? 5.5f : 6.f;
        const float ahead = pad.Forward * scale * (crouched ? 3.f : standing);

        // The controller limits the change of the entire vector to 0.8 m/s
        // per retail step (0x1CC672), then caps the stored speed at 0x1CC722.
        const float x = side - strafe;
        const float z = ahead - forward;
        const float change = x * x + z * z;
        const float limit = .8f * frames;
        if (change > limit * limit)
        {
            const float fraction = limit / std::sqrt(change);
            strafe += x * fraction;
            forward += z * fraction;
        }
        else
        {
            strafe = side;
            forward = ahead;
        }
        const float speed = std::sqrt(strafe * strafe + forward * forward);
        if (speed < .001f)
            return {};
        const float lateral = strafe / speed;
        const float longitudinal = forward / speed;
        // Only the server can propose a different pace. Preserve the native
        // crouch ceiling and the maximum length of the standing input vector.
        const float maximum = crouched ? 2.f : 6.f;
        if (!(ceiling >= 0.f && std::isfinite(ceiling)))
            ceiling = 4.5f;
        const float pace = std::min({ speed, maximum, ceiling });
        if (pace < speed)
        {
            strafe = lateral * pace;
            forward = longitudinal * pace;
        }

        // LookController's lateral axis points toward decreasing world X at zero yaw.
        const float angle = pad.Yaw * (std::numbers::pi_v<float> / 180.f);
        const float sine = std::sin(angle);
        const float cosine = std::cos(angle);
        return { { longitudinal * sine - lateral * cosine, 0, longitudinal * cosine + lateral * sine }, pace };
    }
}
