#include <multiplayer/radio/AudioBridge.hpp>

#include <algorithm>

namespace multiplayer::radio
{
    using namespace foundry::host::platform;
    static_assert(AudioInput::Rate == protocol::Voice::Rate && AudioOutput::Rate == protocol::Voice::Rate);

    void AudioBridge::Record(std::span<const float> samples) noexcept
    {
        while (!samples.empty())
        {
            const auto n = std::min(samples.size(), recording.size() - filled);
            std::copy_n(samples.begin(), n, recording.data() + filled);
            filled += n;
            samples = samples.subspan(n);
            if (filled == recording.size())
            {
                Input.Push(recording);
                filled = 0;
            }
        }
    }

    void AudioBridge::Render(std::span<float> frames, std::uint32_t channels) noexcept
    {
        if (channels != 2 || frames.size() % 2)
        {
            std::ranges::fill(frames, 0.f);
            Speakers = 0;
            return;
        }
        SeatMask heard = 0;
        while (!frames.empty())
        {
            if (offset == playing.Samples.size())
            {
                if (!Output.Pop(playing))
                {
                    std::ranges::fill(frames, 0.f);
                    break;
                }
                offset = 0;
            }
            if (playing.Revision != Revision.load(std::memory_order_acquire))
            {
                offset = playing.Samples.size();
                continue;
            }
            heard |= playing.Active;
            const auto n = std::min(frames.size() / channels, playing.Samples.size() - offset);
            for (std::size_t i = 0; i < n; ++i)
            {
                frames[0] = frames[1] = playing.Samples[offset++];
                frames = frames.subspan(channels);
            }
        }
        Speakers.store(heard, std::memory_order_relaxed);
    }

    void AudioBridge::ClearCapture() noexcept
    {
        filled = 0;
        recording.fill(0);
        Input.Discard();
    }

    void AudioBridge::ClearPlayback() noexcept
    {
        Speakers = 0;
        offset = playing.Samples.size();
        Output.Discard();
    }
}
