#include <multiplayer/campaign/Locomotion.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::campaign
{
    Locomotion Locomotion::Plan(const protocol::Controls& pad) noexcept
    {
        using protocol::Controls;
        if ((pad.Buttons & Controls::Menu) || !(std::abs(pad.Yaw) <= 180) ||
            !(std::abs(pad.Forward) <= 1) || !(std::abs(pad.Strafe) <= 1))
            return {};

        // LookController's lateral axis points toward decreasing world X at zero yaw.
        const float length = std::sqrt(pad.Forward * pad.Forward + pad.Strafe * pad.Strafe);
        if (length < .001f)
            return {};
        const float angle = pad.Yaw * (std::numbers::pi_v<float> / 180.f);
        const float sine = std::sin(angle);
        const float cosine = std::cos(angle);
        const float x = pad.Forward * sine - pad.Strafe * cosine;
        const float z = pad.Forward * cosine + pad.Strafe * sine;
        const float pace = pad.Buttons & (Controls::Crouch | Controls::Aim) ? 2.f : 4.5f;
        return { { x / length, 0, z / length }, pace * std::min(length, 1.f) };
    }
}
