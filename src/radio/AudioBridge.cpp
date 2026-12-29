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
        std::ranges::fill(frames, 0.f);
        Play(frames, {});
    }

    void AudioBridge::Mix(std::span<float> speakers, std::span<float> room) noexcept
    {
        Play(speakers, room);
    }

    void AudioBridge::Play(std::span<float> frames, std::span<float> send) noexcept
    {
        using namespace foundry::host::apu;
        const bool routed = !send.empty();
        const auto channels = routed ? SpeakerCount : 2u;
        SeatMask heard = 0;
        SeatMask local = 0;
        while (!frames.empty())
        {
            if (offset == protocol::Voice::Samples)
            {
                if (!Output.Pop(playing))
                    break;
                offset = 0;
            }
            if (playing.Revision != Revision.load(std::memory_order_acquire))
            {
                offset = protocol::Voice::Samples;
                continue;
            }
            heard |= playing.Active;
            local |= playing.Direct;
            const auto n = std::min(frames.size() / channels, protocol::Voice::Samples - offset);
            for (std::size_t i = 0; i < n; ++i, ++offset)
            {
                frames[FrontLeft] += playing.Left[offset];
                frames[FrontRight] += playing.Right[offset];
                if (routed)
                {
                    frames[BackLeft] += playing.RearLeft[offset];
                    frames[BackRight] += playing.RearRight[offset];
                    send[i] += playing.Room[offset];
                }
                frames = frames.subspan(channels);
            }
            if (routed)
                send = send.subspan(n);
        }
        Speakers.store(heard, std::memory_order_relaxed);
        Direct.store(local, std::memory_order_relaxed);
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
        offset = protocol::Voice::Samples;
        Output.Discard();
    }
}
