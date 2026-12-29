#include <multiplayer/radio/VoiceGate.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::radio
{
    void VoiceGate::Reset() noexcept
    {
        saved = hold = 0;
        history.fill({});
    }

    std::span<const Block> VoiceGate::Process(const Block& input, const Preferences& options) noexcept
    {
        // A settings change can leave the same device open in a menu.
        // Neither a manual press nor a lower old threshold should hold
        // the gate open at half the newly selected level.
        if (mode != options.Input || gain != options.Gain || threshold != options.Threshold)
        {
            Reset();
            mode = options.Input;
            gain = options.Gain;
            threshold = options.Threshold;
        }
        if (mode == Mode::ListenOnly)
            return {};
        auto& block = history[saved];
        float energy = 0.f;
        for (std::size_t i = 0; i < block.size(); ++i)
        {
            const float value = input[i] * gain;
            const float sample = std::isfinite(value) ? std::clamp(value, -1.f, 1.f) : 0.f;
            block[i] = sample;
            energy += sample * sample;
        }
        const float trigger = threshold * (hold ? .5f : 1.f);
        if (options.Input == Mode::PushToTalk || energy >= trigger * trigger * block.size())
            hold = 15;
        else if (hold)
            --hold;
        if (hold)
        {
            const auto frames = std::span(history).first(saved + 1);
            saved = 0;
            return frames;
        }
        if (saved + 1 < history.size())
            ++saved;
        else
        {
            history[0] = history[1];
            history[1] = history[2];
        }
        return {};
    }
}
