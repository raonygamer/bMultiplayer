#include <multiplayer/radio/Radio.hpp>

#include <multiplayer/radio/AudioBridge.hpp>
#include <multiplayer/session/Session.hpp>

#include <runner/platform/ThreadName.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cmath>
#include <thread>
#include <utility>

namespace multiplayer::radio
{
    using namespace foundry::host::platform;
    using protocol::Voice;

    namespace
    {
        /// @return Monotonic milliseconds, independent of campaign pause and timescale.
        std::uint64_t Time() noexcept
        {
            using namespace std::chrono;
            return static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
        }

        /// One frame with its local key press or remote seat incarnation.
        struct Fragment
        {
            std::uint32_t Generation = 0; ///< Never deliver across a new press or player.
            Voice Frame;                  ///< Owned payload, no pointers into the transport.
        };
    }

    /// The only thread which owns the devices and codecs. No title objects cross this boundary.
    class Radio::Worker final
    {
    public:
        /// @param parent Output with the live host audio subsystem.
        explicit Worker(const AudioOutput& parent) :
            host(parent),
            thread([this](std::stop_token stop)
        {
            Run(stop);
        })
        {
        }

        /// Wake the dormant worker for orderly device closure.
        ~Worker()
        {
            thread.request_stop();
            Wake();
        }

        /// Notify the worker when speakers, input or connection state change.
        void Wake() noexcept
        {
            changes.fetch_add(1, std::memory_order_release);
            changes.notify_one();
        }

        AudioBridge Bridge;                                           ///< Lock-free audio transfers.
        std::array<std::atomic<std::uint32_t>, Capacity> Occupants{}; ///< Audible incarnation per slot.
        std::array<AudioQueue<Fragment, 8>, Capacity> Inbound;        ///< Limited queue per talker.
        AudioQueue<Fragment, 4> Outbound;                             ///< Only the title thread sends network packets.
        std::atomic<std::uint32_t> Key = 0;                           ///< Nonzero for the current press only.
        std::atomic<std::uint64_t> Until = 0;                         ///< Stop recording if the title ceases sampling input.
        std::atomic<bool> Connected = false;                          ///< A human is reachable in this room.
        std::atomic<Microphone> Input = Microphone::Closed;           ///< Device state for the HUD.
        std::atomic<bool> Silent = false;                             ///< Unavailable audio output.

    private:
        /// @param stop Ends before the mod and its host output are released.
        void Run(std::stop_token stop)
        {
            runner::platform::NameThisThread("Squad radio");
            while (!stop.stop_requested())
            {
                const auto observed = changes.load(std::memory_order_acquire);
                if (stop.stop_requested())
                    break;
                Capture();
                Play();
                if (recording || playing)
                    std::this_thread::sleep_for(std::chrono::milliseconds(4));
                else
                    changes.wait(observed, std::memory_order_acquire);
            }
            recording.reset();
            playback.reset();
        }

        /// Rechecks the title-thread input lease even when opening a device took a long time.
        void Capture()
        {
            const auto key = Key.load(std::memory_order_acquire);
            const bool valid = key && Time() < Until.load(std::memory_order_relaxed);
            if (current != key || !valid)
            {
                if (current)
                {
                    recording.reset();
                    Bridge.ClearCapture();
                    encoder.End();
                }
                current = valid ? key : 0;
                Input = current ? Microphone::Opening : Microphone::Closed;
                if (current)
                {
                    if (encoder.IsReady())
                        recording = AudioInput::Open(host, Bridge);
                    Input = recording ? Microphone::Live : Microphone::Unavailable;
                }
            }
            if (!recording)
                return;
            Block block;
            while (current == Key.load(std::memory_order_acquire) && Time() < Until.load(std::memory_order_relaxed) && Bridge.Input.Pop(block))
                if (const auto frame = encoder.Encode(block))
                    Outbound.Push({ current, *frame });
        }

        /// Drain per-occupant datagrams and pace decoding from the output callback.
        void Play()
        {
            const auto revision = Bridge.Revision.load(std::memory_order_acquire);
            for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            {
                const auto id = Occupants[slot].load(std::memory_order_acquire);
                if (std::exchange(audience[slot], id) != id)
                    speakers[slot].Reset();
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
                if (playback)
                {
                    playback.reset();
                    Bridge.ClearPlayback();
                }
                Silent = playing = false;
                return;
            }
            if (!playing)
                return;
            if (!playback && !Silent)
            {
                playback = host.OpenStream(Bridge);
                Silent = !playback;
            }
            if (!playback)
            {
                playing = false;
                return;
            }

            while (Bridge.Output.HasSpace())
            {
                AudioBridge::Mix mix;
                mix.Revision = revision;
                bool running = false;
                for (std::uint8_t slot = 0; slot < Capacity; ++slot)
                {
                    if (!audience[slot])
                        continue;
                    Block samples;
                    const auto signal = speakers[slot].Render(samples);
                    running |= speakers[slot].IsActive();
                    if (signal == Signal::Quiet)
                        continue;
                    mix.Active |= 1u << slot;
                    for (std::size_t i = 0; i < samples.size(); ++i)
                        mix.Samples[i] += samples[i];
                }
                playing = running;
                if (!mix.Active && !playing)
                    break;
                const float gain = 1.f / std::sqrt(static_cast<float>(std::max(1, std::popcount(mix.Active))));
                for (auto& sample : mix.Samples)
                    sample = std::clamp(sample * gain, -0.85f, 0.85f);
                Bridge.Output.Push(mix);
                if (!playing)
                    break;
            }
        }

        const AudioOutput& host;                 ///< Borrowed for the lifetime of the mod.
        std::atomic<unsigned> changes = 0;       ///< Wake sequence when neither device has work.
        std::uint32_t current = 0;               ///< Press currently served by the microphone.
        bool playing = false;                    ///< At least one talker needs another playout block.
        Encoder encoder;                         ///< Never called on a device thread.
        std::array<Receiver, Capacity> speakers; ///< Independent loss repair and filter state.
        session::Audience audience{};            ///< Occupants last observed by this thread.
        std::unique_ptr<AudioInput> recording;   ///< Only open during push-to-talk.
        std::unique_ptr<AudioOutput> playback;   ///< Separate from the pausable game mix.
        std::jthread thread;                     ///< Last member so all state exists before capture and outlives the join.
    };

    Radio::Radio(const AudioOutput* host) :
        output(host)
    {
    }

    Radio::~Radio() = default;

    void Radio::Update(session::Session& network, bool pressed)
    {
        const auto room = network.GetRoom();
        const auto local = room.GetLocalPlayer();
        const auto occupant = local < Capacity && (room.Members & ~(1u << local)) ? network.GetParticipant(local) : 0;
        if (!output || !output->IsAudible())
        {
            status = { pressed && occupant ? Microphone::Unavailable : Microphone::Closed, 0, false };
            return;
        }
        if (!worker)
        {
            if (!occupant)
                return;
            worker = std::make_unique<Worker>(*output);
        }
        auto& audio = *worker;
        bool wake = false;
        if (occupant != owner)
        {
            blocked = pressed;
            owner = occupant;
            held = sent = false;
            audio.Key = 0;
            audio.Connected = owner != 0;
            wake = true;
        }
        const auto listeners = network.GetSpeakers();
        bool changed = false;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto id = owner ? listeners[slot] : 0;
            if (id != audio.Occupants[slot].load(std::memory_order_relaxed))
            {
                audio.Occupants[slot] = id;
                changed = true;
            }
            if (id)
                while (const auto frame = network.Listen(slot))
                    wake |= audio.Inbound[slot].Push({ id, *frame });
        }
        if (changed)
        {
            ++audio.Bridge.Revision;
            wake = true;
        }

        const auto now = Time();
        if (!pressed)
            blocked = false;
        else if (held && now >= audio.Until.load(std::memory_order_relaxed))
            blocked = true;
        pressed = pressed && owner && !blocked;
        if (pressed)
            audio.Until.store(now + 250, std::memory_order_relaxed);
        if (held != pressed)
        {
            held = pressed;
            if (pressed && !++press)
                ++press;
            audio.Key = held ? press : 0;
            if (!held && sent)
            {
                network.Speak(Voice{ ++serial });
                sent = false;
            }
            wake = true;
        }
        Fragment encoded;
        while (audio.Outbound.Pop(encoded))
        {
            if (held && encoded.Generation == press)
            {
                encoded.Frame.Serial = ++serial;
                sent |= network.Speak(encoded.Frame);
            }
        }
        if (wake)
            audio.Wake();
        status.Input = held ? audio.Input.load() : Microphone::Closed;
        status.Speakers = owner ? audio.Bridge.Speakers.load() : 0;
        status.Silent = owner && audio.Silent;
    }
}
