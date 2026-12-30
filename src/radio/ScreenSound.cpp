#include <multiplayer/radio/ScreenSound.hpp>

#include <runner/platform/ThreadName.hpp>

#include <algorithm>
#include <chrono>

namespace multiplayer::radio
{
    using foundry::host::platform::AudioOutput;
    using protocol::Voice;

    ScreenSound::ScreenSound(const AudioOutput* output) :
        host(output)
    {
    }

    ScreenSound::~ScreenSound()
    {
        thread.request_stop();
        Wake();
    }

    void ScreenSound::Wake() noexcept
    {
        changes.fetch_add(1, std::memory_order_release);
        changes.notify_one();
    }

    void ScreenSound::StopSending() noexcept
    {
        sender = 0;
        sending = 0;
        outbound.Discard();
        Wake();
    }

    void ScreenSound::Silence() noexcept
    {
        source = 0;
        listening = 0;
        gain = 0.f;
        Wake();
    }

    void ScreenSound::Update(session::Sharing& channel, platform::ScreenShare& capture, std::uint64_t send, std::uint64_t receive, float level)
    {
        if (!thread.joinable())
        {
            if (!send && !receive)
                return;
            thread = std::jthread([this](std::stop_token stop)
            {
                Run(stop);
            });
        }
        // A listener can leave and rejoin the very same stream. Never let
        // PCM or compressed packets from the old subscription cross that gap.
        if (sender != send)
        {
            sender = send;
            sending = send ? ++interval : 0;
        }
        if (source != receive)
        {
            source = receive;
            listening = receive ? ++interval : 0;
        }
        send = sending.load();
        receive = listening.load();
        gain = level;
        if (send)
        {
            Tagged<Block> pcm;
            pcm.ID = send;
            while (captureQueue.HasSpace() && capture.ReadAudio(pcm.Data))
                captureQueue.Push(pcm);
        }
        Tagged<Voice> packet;
        for (unsigned i = 0; i < 8 && outbound.Pop(packet); ++i)
            if (send && packet.ID == send)
                channel.Play(packet.Data);
        if (receive)
            while (const auto voice = channel.Listen())
                inbound.Push({ receive, *voice });
        if (send || receive)
            Wake();
    }

    void ScreenSound::Run(std::stop_token stop)
    {
        runner::platform::NameThisThread("Screen audio");
        std::unique_ptr<AudioOutput> output;
        Receiver receiver;
        std::unique_ptr<Encoder> encoder;
        std::uint64_t publisher = 0;
        std::uint64_t listener = 0;
        std::uint32_t serial = 0;
        while (!stop.stop_requested())
        {
            const auto observed = changes.load(std::memory_order_acquire);
            if (stop.stop_requested())
                break;
            const auto send = sending.load();
            if (send != publisher)
            {
                publisher = send;
                encoder = send ? std::make_unique<Encoder>(Encoder::Mode::Playback) : nullptr;
            }
            Tagged<Block> input;
            while (captureQueue.Pop(input))
                if (encoder && input.ID == send)
                    if (auto frame = encoder->Encode(input.Data))
                    {
                        frame->Serial = ++serial;
                        outbound.Push({ send, *frame });
                    }

            const auto receive = listening.load();
            if (receive != listener)
            {
                listener = receive;
                receiver.Reset();
                output.reset();
                // No device callback exists during this reset.
                decoded.Discard();
                cursor = Voice::Samples;
                if (listener && host && host->IsAudible())
                    output = host->OpenStream(*this);
            }
            Tagged<Voice> next;
            while (inbound.Pop(next))
                if (output && next.ID == receive)
                    receiver.Push(next.Data);
            if (output && decoded.HasSpace() && receiver.IsActive())
            {
                Tagged<Block> samples = { receive, {} };
                receiver.Render(samples.Data);
                decoded.Push(samples);
            }
            if (send || output)
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            else
                changes.wait(observed, std::memory_order_acquire);
        }
    }

    void ScreenSound::Render(std::span<float> frames, std::uint32_t channels) noexcept
    {
        const auto id = listening.load();
        const float level = gain.load();
        while (channels && frames.size() >= channels && id)
        {
            if (cursor == Voice::Samples)
            {
                if (!decoded.Pop(current))
                    break;
                cursor = 0;
            }
            const auto length = std::min(frames.size() / channels, Voice::Samples - cursor);
            for (std::size_t i = 0; i < length; ++i)
            {
                const float value = current.ID == id ? std::clamp(current.Data[cursor] * level, -1.f, 1.f) : 0.f;
                std::fill_n(frames.begin(), channels, value);
                ++cursor;
                frames = frames.subspan(channels);
            }
        }
        std::ranges::fill(frames, 0.f);
    }
}
