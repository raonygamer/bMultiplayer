#include <multiplayer/campaign/PlayerTrack.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param player Sender's latest ready sample.
        /// @return Bounded camera basis, retaining lean if the axes are usable.
        Joint Camera(const Player& player) noexcept
        {
            const auto& view = player.View;
            const Joint frame{ view[0], view[1], view[2], view[3] };
            const auto orthogonal = [&](const Vector& axis, unsigned basis)
            {
                const auto projected = frame.Inverse(axis);
                for (unsigned i = 0; i < 3; ++i)
                    if (!(std::abs(projected[i] - (i == basis ? 1.f : 0.f)) < .01f))
                        return false;
                return true;
            };
            if (orthogonal(frame.Right, 0) && orthogonal(frame.Up, 1) && orthogonal(frame.Forward, 2))
                return frame;
            constexpr float Radians = std::numbers::pi_v<float> / 180.f;
            const float x = std::sin(player.Yaw * Radians), z = std::cos(player.Yaw * Radians);
            const float y = std::sin(player.Pitch * Radians), horizontal = std::cos(player.Pitch * Radians);
            return { { z, 0, -x }, { -x * y, horizontal, -z * y }, { x * horizontal, y, z * horizontal }, frame.Position };
        }

        /// @param first Previous sample.
        /// @param second Latest sample.
        /// @param t Time between samples in [0,1].
        /// @return The interpolated pose, facing and gait on the shortest arc.
        PlayerFrame Blend(const PlayerFrame& first, const PlayerFrame& second, float t) noexcept
        {
            PlayerFrame result;
            result.View = Joint::Blend(first.View, second.View, t);
            for (unsigned i = 0; i < 3; ++i)
                result.Feet[i] = std::lerp(first.Feet[i], second.Feet[i], t);
            result.Yaw = std::remainder(first.Yaw + std::remainder(second.Yaw - first.Yaw, 360.f) * t, 360.f);
            result.Pitch = std::lerp(first.Pitch, second.Pitch, t);
            const float x = std::lerp(first.Direction[0] * first.Speed, second.Direction[0] * second.Speed, t);
            const float z = std::lerp(first.Direction[2] * first.Speed, second.Direction[2] * second.Speed, t);
            result.Speed = std::sqrt(x * x + z * z);
            if (result.Speed > .001f)
                result.Direction = { x / result.Speed, 0, z / result.Speed };
            return result;
        }
    }

    float PlayerFrame::GaitSpeed() const noexcept
    {
        constexpr float Radians = std::numbers::pi_v<float> / 180.f;
        const float along = Direction[0] * std::sin(Yaw * Radians) + Direction[2] * std::cos(Yaw * Radians);
        const float sprint = std::clamp((along - .72f) / .24f, 0.f, 1.f);
        return std::lerp(std::min(2.8f, Speed), Speed, sprint);
    }

    void PlayerTrack::Update(const Player& player, std::uint64_t arrival, std::uint64_t now, std::uint32_t participant) noexcept
    {
        if (identity != participant || received != arrival || load != player.Load || unit != player.Unit || !identity)
        {
            const auto step = arrival - received;
            const float x = player.Feet[0] - to.Feet[0], y = player.Feet[1] - to.Feet[1], z = player.Feet[2] - to.Feet[2];
            const bool continuous = identity && identity == participant && load == player.Load && unit == player.Unit &&
                                    step > 0 && step < 150 && !player.Joining && !player.Down && x * x + y * y + z * z < 4.f;
            from = to;
            to = { Camera(player), player.Feet, {}, 0.f, player.Yaw, player.Pitch };
            const float length = std::hypot(player.Movement[0], player.Movement[2]);
            if (player.Playing && length > .01f && length < 2.f && player.Speed > .1f)
            {
                to.Direction = { player.Movement[0] / length, 0, player.Movement[2] / length };
                to.Speed = std::min(player.Speed, 6.5f);
            }
            duration = continuous ? static_cast<std::uint8_t>(std::clamp<std::uint64_t>(step, 8, 60)) : 0;
            identity = participant;
            received = arrival;
            load = player.Load;
            unit = player.Unit;
        }
        const auto elapsed = now - received;
        frame = elapsed < duration ? Blend(from, to, static_cast<float>(elapsed) / duration) : to;
        if (elapsed > 150)
        {
            frame.Speed = 0;
            frame.Direction = {};
        }
    }
}
