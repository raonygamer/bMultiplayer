#include <multiplayer/radio/RadioWorker.hpp>

#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <runner/Disc.hpp>
#include <runner/platform/ThreadName.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <utility>
#include <vector>

namespace multiplayer::radio
{
    using namespace foundry::host::platform;

    std::uint64_t RadioWorker::Time() noexcept
    {
        using namespace std::chrono;
        return static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
    }

    RadioWorker::RadioWorker(const AudioOutput& parent, foundry::host::apu::Mixer* mixer) :
        host(parent),
        bus(mixer),
        thread([this](std::stop_token stop)
    {
        Run(stop);
    })
    {
    }

    RadioWorker::~RadioWorker()
    {
        thread.request_stop();
        Wake();
    }

    void RadioWorker::Publish(const Scene& value)
    {
        const std::scoped_lock lock(snapshot);
        pending = value;
    }

    void RadioWorker::Wake() noexcept
    {
        changes.fetch_add(1, std::memory_order_release);
        changes.notify_one();
    }

    void RadioWorker::Run(std::stop_token stop)
    {
        runner::platform::NameThisThread("Squad radio");
        try
        {
            const auto* disc = foundry::GetRunner().Disc;
            constexpr auto Path = "levels/level_01/spch_en.bks";
            if (!cues.Prepare(disc && disc->Contains(Path) ? disc->ReadFile(Path) : std::vector<std::byte>{}))
                foundry::Logger::Warn("multiplayer: using fallback radio static for missing or modified speech");
        }
        catch (const std::exception& error)
        {
            cues.Prepare({});
            foundry::Logger::Warn("multiplayer: reading radio static: {}", error.what());
        }
        while (!stop.stop_requested())
        {
            const auto observed = changes.load(std::memory_order_acquire);
            if (stop.stop_requested())
                break;
            {
                const std::scoped_lock lock(snapshot);
                scene = pending;
            }
            Capture();
            Play();
            if (recording || playing)
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
            else
                changes.wait(observed, std::memory_order_acquire);
        }
        recording.reset();
        Detach();
    }

    void RadioWorker::Capture()
    {
        const auto key = Key.load(std::memory_order_acquire);
        const bool valid = key && Time() < Until.load(std::memory_order_relaxed);
        if (current != key || !valid)
        {
            if (current)
            {
                recording.reset();
                Bridge.ClearCapture();
                gate.Reset();
                encoder.End();
            }
            current = valid ? key : 0;
            Input = current ? Microphone::Opening : Microphone::Closed;
            if (current)
            {
                if (encoder.IsReady())
                    recording = AudioInput::Open(host, Bridge);
                Input = recording ? Microphone::Listening : Microphone::Unavailable;
            }
        }
        if (!recording)
            return;
        Block block;
        while (current == Key.load(std::memory_order_acquire) && Time() < Until.load(std::memory_order_relaxed) && Bridge.Input.Pop(block))
        {
            const auto frames = gate.Process(block, scene.Options);
            Input = gate.IsOpen() ? Microphone::Live : Microphone::Listening;
            if (!gate.IsOpen())
            {
                if (const auto end = encoder.End())
                    Outbound.Push({ current, *end });
            }
            for (const auto& sample : frames)
                if (const auto frame = encoder.Encode(sample))
                    Outbound.Push({ current, *frame });
        }
    }

    void RadioWorker::Detach()
    {
        if (attached)
            bus->RemoveAuxiliary(Bridge);
        attached = false;
        playback.reset();
        Bridge.ClearPlayback();
        room.reset();
    }

    void RadioWorker::Play()
    {
        const auto revision = Bridge.Revision.load(std::memory_order_acquire);
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto id = Occupants[slot].load(std::memory_order_acquire);
            if (std::exchange(audience[slot], id) != id)
            {
                speakers[slot].Reset();
                spatial[slot].Reset();
                if (room)
                    room->Reset();
            }
            Fragment packet;
            while (Inbound[slot].Pop(packet))
                if (packet.Generation == id && id)
                {
                    speakers[slot].Push(packet.Frame);
                    playing = true;
                }
        }
        if (!Connected.load(std::memory_order_acquire))
        {
            if (attached || playback)
                Detach();
            Silent = playing = false;
            return;
        }
        if (!playing)
            return;
        if (!attached && !playback && !Silent)
        {
            attached = bus && bus->AddAuxiliary(Bridge);
            if (!attached)
                playback = host.OpenStream(Bridge);
            Silent = !attached && !playback;
        }
        if (!attached && !playback)
        {
            playing = false;
            return;
        }

        while (Bridge.Output.HasSpace())
        {
            scene.Field.Surround = attached && host.GetChannels() >= foundry::host::apu::SpeakerCount;
            OutputBlock mix;
            mix.Revision = revision;
            bool running = false;
            for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            {
                if (!audience[slot])
                    continue;
                Block samples;
                const auto signal = speakers[slot].Render(samples);
                running |= speakers[slot].IsActive();
                if (signal == Signal::Quiet && !spatial[slot].HasTail())
                    continue;
                mix.Active |= 1u << slot;
                if (!spatial[slot].Locate(scene.Field, slot, scene.Options.Distance))
                    mix.Direct |= 1u << slot;
                spatial[slot].Add(samples, signal, scene.Options, cues, mix);
                running |= spatial[slot].HasTail();
            }
            const auto space = scene.Field.Environment;
            if (space != Space::Native && mix.Active && !room)
                room = std::make_unique<RoomEffect>();
            const bool tail = room && room->Render(mix, space, scene.Field.Surround);
            playing = running || tail;
            if (!mix.Active && !playing)
                break;
            const float gain = 1.f / std::sqrt(static_cast<float>(std::max(1, std::popcount(mix.Active))));
            for (auto* channel : { &mix.Left, &mix.Right, &mix.RearLeft, &mix.RearRight, &mix.Room })
                for (auto& sample : *channel)
                    sample = std::clamp(sample * gain, -0.85f, 0.85f);
            Bridge.Output.Push(mix);
            if (!playing)
                break;
        }
    }
}
