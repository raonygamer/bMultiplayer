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
            auto fallback = Joint::View(player.Yaw, player.Pitch);
            fallback.Position = frame.Position;
            return fallback;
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

        /// @param previous Gait used by the previous draw.
        /// @param pose New interpolated pose. Only locomotion is filtered.
        /// @param step Time since the last update in milliseconds.
        void Stride(const PlayerFrame& previous, PlayerFrame& pose, std::uint64_t step) noexcept
        {
            // Movement is derived from displacement. On stopping, capsule
            // corrections of a few centimetres can flip the selected stride
            // through 180 degrees in one frame. Brake through neutral without
            // moving the hit capsule or delaying the sight line.
            float x = previous.Speed * previous.Direction[0];
            float z = previous.Speed * previous.Direction[2];
            const float along = x * pose.Direction[0] + z * pose.Direction[2];
            const auto speed = pose.Speed < .2f || (along < 0.f && pose.Speed < .8f) ? 0.f : pose.Speed;
            const auto dx = speed * pose.Direction[0] - x;
            const auto dz = speed * pose.Direction[2] - z;
            const auto change = std::sqrt(dx * dx + dz * dz);
            const auto limit = static_cast<float>(step) * .045f;
            const auto scale = change > limit ? limit / change : 1.f;
            x += dx * scale;
            z += dz * scale;
            pose.Speed = std::sqrt(x * x + z * z);
            pose.Direction = pose.Speed > .001f ? Vector{ x / pose.Speed, 0, z / pose.Speed } : Vector{};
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
        auto next = elapsed < duration ? Blend(from, to, static_cast<float>(elapsed) / duration) : to;
        if (elapsed > 150 || !player.Playing || player.Down || player.Joining)
        {
            next.Speed = 0;
            next.Direction = {};
        }
        else if (duration && now - sampled < 150)
            Stride(frame, next, now - sampled);
        sampled = now;
        frame = next;
    }
}
