#pragma once

#include <multiplayer/radio/AudioBridge.hpp>
#include <multiplayer/radio/Radio.hpp>
#include <multiplayer/radio/RoomEffect.hpp>

#include <mutex>
#include <thread>

namespace multiplayer::radio
{
    /// The only thread which owns the devices and codecs. No title objects cross this boundary.
    class RadioWorker final
    {
    public:
        /// One frame with its local key press or remote seat incarnation.
        struct Fragment
        {
            std::uint32_t Generation = 0; ///< Never deliver across a new press or player.
            protocol::Voice Frame;        ///< Owned payload, no pointers into the transport.
        };

        /// Bounded copy of the listener and speaker positions, never title pointers.
        struct Scene
        {
            Preferences Options; ///< Local controls.
            SoundField Field;    ///< World state at the listener.
        };

        /// @return Monotonic milliseconds, independent of campaign pause and timescale.
        static std::uint64_t Time() noexcept;

        /// @param parent Output with the live host audio subsystem.
        /// @param mixer Shared speaker mix, borrowed until the worker joins.
        RadioWorker(const foundry::host::platform::AudioOutput& parent, foundry::host::apu::Mixer* mixer);
        /// Wake the dormant worker for orderly device closure.
        ~RadioWorker();

        /// @param value Latest title-thread copy. Neither audio callback takes this lock.
        void Publish(const Scene& value);

        /// Notify the worker when speakers, input or connection state change.
        void Wake() noexcept;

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
        void Run(std::stop_token stop);
        /// Rechecks the title-thread input lease even when opening a device took a long time.
        /// @param key Press observed before copying its associated device preferences.
        void Capture(std::uint32_t key);
        /// Detach under the mixer's callback lock, then discard unplayed samples.
        void Detach();
        /// Drain per-occupant datagrams and pace decoding from the output callback.
        void Play();

        const foundry::host::platform::AudioOutput& host;               ///< Borrowed for the lifetime of the mod.
        foundry::host::apu::Mixer* bus;                                 ///< Title's listener and reverb.
        bool attached = false;                                          ///< Callback is registered with the title mixer.
        ReceiverCues cues;                                              ///< Shared by all talkers. Loaded before opening devices.
        std::array<Acoustics, Capacity> spatial;                        ///< Independent ear delays and transfer history.
        std::unique_ptr<RoomEffect> room;                               ///< Allocated lazily on the decoder thread, shared by all speakers.
        VoiceGate gate;                                                 ///< Optional local activity detection.
        std::mutex snapshot;                                            ///< Only protects copying the current scene.
        Scene pending;                                                  ///< Latest published controls and positions.
        Scene scene;                                                    ///< Device-worker snapshot.
        std::atomic<unsigned> changes = 0;                              ///< Wake sequence when neither device has work.
        std::uint32_t current = 0;                                      ///< Press currently served by the microphone.
        bool playing = false;                                           ///< At least one talker needs another playout block.
        Encoder encoder;                                                ///< Never called on a device thread.
        std::array<Receiver, Capacity> speakers;                        ///< Independent loss repair and filter state.
        std::array<std::uint32_t, Capacity> audience{};                 ///< Occupants last observed by this thread.
        std::unique_ptr<foundry::host::platform::AudioInput> recording; ///< Open only while the local user authorizes capture.
        std::unique_ptr<foundry::host::platform::AudioOutput> playback; ///< Separate from the pausable game mix.
        std::jthread thread;                                            ///< Last member so all state exists before capture and outlives the join.
    };
}
