#include <multiplayer/campaign/SoldierMotion.hpp>

#include <foundry/black/FirstPersonFile.hpp>
#include <foundry/black/ResourceKey.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::campaign
{
    using black::ResourceKey;

    bool SoldierMotion::Bind(Identity identity, std::uint64_t weapon, float time) noexcept
    {
        if (identity == owner && weapon == key && time >= previous)
            return false;
        *this = {};
        owner = identity;
        key = weapon;
        previous = time;
        return true;
    }

    void SoldierMotion::Fire(float time, float interval, unsigned rounds) noexcept
    {
        if (time == shot)
            return;
        const auto gap = time - shot;
        period = std::clamp(interval, .025f, 4.f);
        sequence = gap > 0 && gap < period * 1.7f ? sequence + 1 : 0;
        take = owner[0] ^ owner[1] ^ rounds;
        shot = time;
        length = 0.f;
        empty = false;
    }

    void SoldierMotion::Reload(const WeaponClips& clips, float time) noexcept
    {
        if (time < loading + length || !clips.Reload.Frames)
            return;
        loading = time;
        length = clips.Reload.Frames / 60.f;
    }

    Joint SoldierMotion::Sight(float time, const std::array<float, 4>& angles, Vector target, bool aiming) noexcept
    {
        // Head angles include idle glances. Use the torso at rest and the
        // weapon target in combat. The target can survive losing sight of an
        // actor, so reject a ray that now points away from the aiming cone.
        float heading = aiming ? angles[2] : angles[1];
        float elevation = -angles[3];
        const float horizontal = target[0] * target[0] + target[2] * target[2];
        if (aiming && horizontal > .0001f)
        {
            constexpr float Degrees = 180.f / std::numbers::pi_v<float>;
            const float bearing = std::atan2(target[0], target[2]) * Degrees;
            const float vertical = std::atan2(target[1], std::sqrt(horizontal)) * Degrees;
            if (std::abs(std::remainder(bearing - heading, 360.f)) < 32.f && std::abs(vertical - elevation) < 32.f)
            {
                heading = bearing;
                elevation = vertical;
            }
        }
        if (turning < 0.f || time - turning > .25f)
        {
            yaw = heading;
            pitch = elevation;
        }
        else
        {
            const auto delta = std::max(time - turning, 0.f);
            const auto weight = std::min(1.f, delta * (aiming ? 18.f : 10.f));
            const auto limit = delta * 450.f;
            yaw += std::clamp(std::remainder(heading - yaw, 360.f) * weight, -limit, limit);
            pitch += std::clamp((elevation - pitch) * weight, -limit, limit);
        }
        turning = time;
        return Joint::View(yaw, pitch);
    }

    ArmPose SoldierMotion::Sample(const WeaponClips& clips, float time, bool reload, bool aim, unsigned rounds, float& phase, ClipPose& frame) noexcept
    {
        const float delta = std::clamp(time - previous, 0.f, .15f);
        previous = time;
        phase = 0.f;
        const auto& rest = clips.Shots.front().Keys.front();
        frame = rest;
        const float age = time - shot;
        // AI action 10 lasts only until the magazine is refilled. The
        // animation runs until the next shot or the end of the clip.
        if ((reload && !requested) || (empty && rounds > 0))
            Reload(clips, time);
        requested = reload;
        empty = rounds == 0;
        const bool loadingWeapon = time >= loading && time < loading + length;
        const bool sighted = !loadingWeapon && (aim || age < 1.25f);
        raised = std::clamp(raised + (sighted ? 8.f : -6.f) * delta, 0.f, 1.f);
        ArmPose pose;
        pose.Aiming = sighted;
        pose.Raised = raised;
        if (loadingWeapon)
        {
            const auto progress = std::clamp((time - loading) / length, 0.f, 1.f);
            phase = progress * (clips.Reload.Frames - 1.f);
            frame = clips.Reload.At(phase);
            pose.Action = Player::Reloading;
            pose.Released = std::clamp(std::min(progress, 1.f - progress) * 12.f, 0.f, 1.f);
            if ((key == *ResourceKey::Encode("BG1_GK1") && phase >= 74.f) || (key == *ResourceKey::Encode("BG1_SMG") && phase >= 162.f))
                pose.Released = 0.f;
        }
        else if (period > 0.f && age >= 0.f)
        {
            const auto& clip = clips.Shots[take % clips.Count];
            const unsigned stride = black::FirstPersonFile::ShotStride(key);
            if (stride)
            {
                // Only use the next impulse when the native weapon has
                // fired. A short burst must not play the rest of the loop.
                const auto strokes = std::max(1u, static_cast<unsigned>(clip.Frames) / stride);
                const auto start = static_cast<float>((sequence % strokes) * stride);
                phase = start + static_cast<float>(stride) * std::min(age / period, 1.f);
                const float fade = std::clamp((age - period) * 11.f, 0.f, 1.f);
                if (fade < 1.f)
                {
                    frame = ClipPose::Blend(clip.At(phase), rest, fade);
                    pose.Action = Player::Firing;
                }
            }
            else
            {
                const auto seconds = std::min(clip.Frames / 60.f, period);
                if (age < seconds)
                {
                    phase = (clip.Frames - 1.f) * age / seconds;
                    frame = clip.At(phase);
                    pose.Action = Player::Firing;
                }
            }
        }
        // Remove the view model's resting bore offset about the trigger palm.
        // The AI already supplies an absolute aim direction.
        const auto& base = rest.Gun;
        Joint zero{ { base.Right[0], base.Up[0], base.Forward[0] }, { base.Right[1], base.Up[1], base.Forward[1] }, { base.Right[2], base.Up[2], base.Forward[2] } };
        const auto pivot = zero.Rotate(base.Position);
        for (unsigned i = 0; i < 3; ++i)
            zero.Position[i] = base.Position[i] - pivot[i];
        pose.Gun = zero.Transform(frame.Gun);
        pose.Support = zero.Transform(frame.Support);
        return pose;
    }
}
