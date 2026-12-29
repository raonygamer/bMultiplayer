#include <multiplayer/radio/Acoustics.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::radio
{
    namespace apu = foundry::host::apu; ///< Console speaker and ear placement.

    void Acoustics::Reset() noexcept
    {
        source.Mix.EarPosition = 0;
        std::ranges::fill(source.Mix.Ear, 0.f);
        placed = keyed = false;
        low = high = 0.f;
        target = current = {};
    }

    bool Acoustics::Locate(const SoundField& field, std::uint8_t slot, float distance) noexcept
    {
        const bool prior = placed && target.Radio > 0;
        target = {};
        if (slot < Capacity && (field.Nearby & (1u << slot)) && distance > 0)
        {
            const auto& head = field.Heads[slot];
            const auto& eye = field.Listener.Position;
            const float separation = std::hypot(head[0] - eye[0], head[1] - eye[1], head[2] - eye[2]);
            const float threshold = prior ? distance - std::min(5.f, distance * .2f) : distance;
            if (separation <= threshold)
            {
                source.Is3D = true;
                source.MinDistance = 3.f;
                source.RolloffFactor = .09f;
                std::ranges::copy(head, source.Position3D);
                const auto point = apu::PlaceVoice(source, field.Listener, field.Surround, false);
                const float pan = std::sin(point.Azimuth * std::numbers::pi_v<float> / 180.f) * .8f;
                target.Delay = apu::InterauralDelay(point.Azimuth, field.Surround);
                target.Left = std::sqrt(1.f - pan);
                target.Right = std::sqrt(1.f + pan);
                target.Front = point.Front * point.Attenuation;
                target.Rear = point.Back * point.Attenuation;
                target.Radio = 0.f;
            }
        }
        if (!placed || !keyed)
            current = target;
        placed = true;
        return target.Radio > 0.f;
    }

    void Acoustics::Add(const Block& samples, Signal signal, const Preferences& options, OutputBlock& output) noexcept
    {
        if (signal == Signal::Quiet)
            return;
        const bool release = signal == Signal::Release;
        // Cross the distance boundary over four codec blocks, even in the middle of a word.
        const float blend = std::clamp(target.Radio - current.Radio, -.25f, .25f);
        const bool switching = target.Radio != current.Radio;
        const float ramp = switching ? std::abs(blend / (target.Radio - current.Radio)) : 1.f;
        const auto approach = [ramp](float a, float b)
        {
            return std::lerp(a, b, ramp);
        };
        const Route finish = { approach(current.Delay, target.Delay), approach(current.Front, target.Front),
                               approach(current.Rear, target.Rear), approach(current.Left, target.Left),
                               approach(current.Right, target.Right), current.Radio + blend };
        float hiss = keyed ? .0005f : .038f;
        if (release)
            hiss = .055f;
        for (std::size_t i = 0; i < samples.size(); ++i)
        {
            const float t = static_cast<float>(i + 1) / static_cast<float>(samples.size());
            const float dry = std::isfinite(samples[i]) ? std::clamp(samples[i], -1.f, 1.f) : 0.f;
            float voice = dry;
            if (options.Colour && (current.Radio || finish.Radio))
            {
                noise = noise * 1664525u + 1013904223u;
                const float white = static_cast<float>(noise >> 8) * (1.f / 8388608.f) - 1.f;
                // Keep distant speech intelligible, with gentle bass cut and a short key noise.
                low += .022f * (dry - low);
                high += .55f * (dry - low + white * hiss - high);
                hiss += ((release ? 0.f : .0005f) - hiss) * .005f;
                voice = std::lerp(dry, high, std::lerp(current.Radio, finish.Radio, t));
            }
            const float level = voice * options.Volume;
            const float delay = std::lerp(current.Delay, finish.Delay, t);
            source.Mix.PushEar(level);
            const float left = source.Mix.EarAt(delay) * std::lerp(current.Left, finish.Left, t);
            const float right = source.Mix.EarAt(-delay) * std::lerp(current.Right, finish.Right, t);
            const float front = std::lerp(current.Front, finish.Front, t);
            const float rear = std::lerp(current.Rear, finish.Rear, t);
            output.Left[i] += left * front;
            output.Right[i] += right * front;
            output.RearLeft[i] += left * rear;
            output.RearRight[i] += right * rear;
            output.Room[i] += level * options.Reverb * std::max(front, rear);
        }
        current = finish;
        keyed = !release;
        if (release || (!current.Radio && !target.Radio))
            low = high = 0.f;
    }
}
