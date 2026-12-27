#include <multiplayer/session/Movement.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::session
{
    namespace
    {
        constexpr float GroundRate = 7.5f;   ///< Running, including margin beyond the stock 6.5 m/s.
        constexpr float VerticalRate = 24.f; ///< Short drops and stair steps.
        constexpr float GroundBurst = 1.5f;  ///< Maximum banked movement between regular samples.
        constexpr float VerticalBurst = 3.f; ///< One level change on a staircase.
    }

    bool Movement::Near(const Vector& a, const Vector& b, float radius) noexcept
    {
        const auto x = a[0] - b[0];
        const auto y = a[1] - b[1];
        const auto z = a[2] - b[2];
        return x * x + y * y + z * z <= radius * radius;
    }

    void Movement::Place(const Vector& point, std::uint64_t now) noexcept
    {
        position = point;
        updated = now;
        placed = true;
        horizontal = GroundBurst;
        vertical = VerticalBurst;
    }

    bool Movement::IsPlaced() const noexcept
    {
        return placed;
    }

    const Vector& Movement::GetPosition() const noexcept
    {
        return position;
    }

    bool Movement::Step(const Vector& point, std::uint64_t now) noexcept
    {
        if (!placed || now < updated)
            return false;
        // Loss may delay the next real step. Never turn a long idle period into
        // a permanent stockpile of distance or charge the same delay twice.
        const auto gap = std::min<std::uint64_t>(now - updated, 2000);
        updated = now;
        const float seconds = static_cast<float>(gap) * .001f;
        const float allowance = horizontal + seconds * GroundRate;
        const float height = vertical + seconds * VerticalRate;
        const float x = position[0] - point[0];
        const float z = position[2] - point[2];
        const float distance = std::sqrt(x * x + z * z);
        const float rise = std::abs(position[1] - point[1]);
        const bool valid = distance <= allowance && rise <= height;
        horizontal = std::min(GroundBurst, valid ? allowance - distance : allowance);
        vertical = std::min(VerticalBurst, valid ? height - rise : height);
        if (valid)
            position = point;
        return valid;
    }
}
