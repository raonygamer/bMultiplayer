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

        constexpr std::uint64_t Gap = 150;     ///< A longer break terminates the current motion.
        constexpr std::uint64_t Horizon = 100; ///< Maximum lead of queued motion in milliseconds.

        constexpr std::uint64_t Recovery = 400; ///< Hold the delay for twelve updates after a burst.

        /// @param player Gameplay sample for this pose.
        /// @return Whether the player can move under their own control.
        bool CanMove(const Player& player) noexcept
        {
            return player.Playing && !player.Joining && !player.Down;
        }

        /// @param player Gameplay sample for this position and camera.
        /// @return Visual pose before stride filtering.
        PlayerFrame Pose(const Player& player) noexcept
        {
            PlayerFrame result{ Camera(player), player.Feet, {}, 0.f, player.Yaw, player.Pitch };
            const float length = std::hypot(player.Movement[0], player.Movement[2]);
            if (CanMove(player) && length > .01f && length < 2.f && player.Speed > .1f)
            {
                result.Direction = { player.Movement[0] / length, 0, player.Movement[2] / length };
                result.Speed = std::min(player.Speed, 6.5f);
            }
            return result;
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

    bool PlayerTrack::Crossing(const Player& player, std::uint32_t participant, unsigned current) const noexcept
    {
        if (!unit || !identity || participant != identity || player.Level != level || player.Load != load || player.Joining)
            return false;
        return (current == unit && player.Unit == unit + 1u) || (current == unit + 1u && player.Unit == unit);
    }

    bool PlayerTrack::Continuous(const Player& player, std::uint32_t participant) const noexcept
    {
        return active && identity && participant == identity && player.Level == level && player.Unit == unit && player.Load == load &&
               CanMove(player);
    }

    void PlayerTrack::Remember(const Player& player, std::uint32_t participant) noexcept
    {
        identity = participant;
        active = CanMove(player);
        level = player.Level;
        load = player.Load;
        unit = player.Unit;
        stamp = player.SampleTime;
    }

    void PlayerTrack::UpdateLocal(const Player& player, std::uint64_t now, std::uint32_t participant) noexcept
    {
        auto next = Pose(player);
        if (Continuous(player, participant) && now - sampled < Gap)
            Stride(frame, next, now - sampled);
        Remember(player, participant);
        sampled = now;
        count = 0;
        frame = next;
    }

    void PlayerTrack::Compress(std::uint64_t due, std::uint64_t limit) noexcept
    {
        // A burst can fill the entire horizon. Shortening only the last leg
        // would make the character cover most of a step in a single draw.
        auto& start = samples[first];
        if (start.Due < sampled)
            start = { frame, sampled };
        const auto available = limit - start.Due;
        const auto remaining = due - start.Due;
        auto preceding = start.Due;
        for (unsigned i = 1; i < count; ++i)
        {
            auto& time = samples[(first + i) % samples.size()].Due;
            const auto scaled = start.Due + (time - start.Due) * available / remaining;
            time = std::clamp(scaled, preceding + 1, limit - (count - i));
            preceding = time;
        }
    }

    void PlayerTrack::Push(const Player& player, std::uint64_t arrival, std::uint32_t participant) noexcept
    {
        const auto step = static_cast<std::uint16_t>(player.SampleTime - stamp);
        const auto pose = Pose(player);
        auto due = arrival;
        if (count && Continuous(player, participant) && step && step < Gap && arrival - received < Gap)
        {
            const auto last = static_cast<std::uint8_t>((first + count - 1) % samples.size());
            auto& previous = samples[last];
            const auto& feet = previous.Pose.Feet;
            const float x = pose.Feet[0] - feet[0], y = pose.Feet[1] - feet[1], z = pose.Feet[2] - feet[2];
            if (x * x + y * y + z * z < 4.f)
            {
                // Keep spacing in server time. If the last sample has already
                // been shown, resume from it without replaying an earlier pose.
                if (previous.Due <= arrival)
                {
                    first = last;
                    count = 1;
                    previous.Due = arrival;
                    relax = arrival + Recovery;
                }
                // Let a burst drain before reclaiming a millisecond per sample.
                due = previous.Due + step - (arrival >= relax && step > 1 ? 1 : 0);
                const auto limit = std::max(arrival, sampled) + Horizon;
                if (due > limit)
                {
                    Compress(due, limit);
                    due = limit;
                }
            }
        }
        if (due == arrival)
        {
            first = count = 0;
            frame = pose;
        }
        if (count == samples.size())
        {
            first = (first + 1) % samples.size();
            --count;
        }
        samples[(first + count++) % samples.size()] = { pose, due };
        received = arrival;
        Remember(player, participant);
    }

    void PlayerTrack::Update(const Player& player, std::uint64_t arrival, std::uint64_t now, std::uint32_t participant) noexcept
    {
        if (!count || player.SampleTime != stamp || received != arrival || identity != participant || level != player.Level || load != player.Load ||
            unit != player.Unit || active != CanMove(player))
            Push(player, arrival, participant);
        while (count > 1 && samples[(first + 1) % samples.size()].Due <= now)
        {
            first = (first + 1) % samples.size();
            --count;
        }
        const auto& a = samples[first];
        auto next = a.Pose;
        if (count > 1 && now > a.Due)
        {
            const auto& b = samples[(first + 1) % samples.size()];
            // Millisecond rounding must not keep a stopped player one frame short.
            if (!b.Pose.Speed && b.Due - now <= 1)
                next = b.Pose;
            else
                next = Blend(a.Pose, b.Pose, static_cast<float>(now - a.Due) / (b.Due - a.Due));
        }
        if (now - received >= Gap || !active)
        {
            next.Speed = 0;
            next.Direction = {};
        }
        else if (now - sampled < Gap)
            Stride(frame, next, now - sampled);
        sampled = now;
        frame = next;
    }
}
