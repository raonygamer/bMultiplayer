#pragma once

#include <foundry/host/platform/AudioOutput.hpp>
#include <multiplayer/platform/ScreenShare.hpp>
#include <multiplayer/radio/AudioQueue.hpp>
#include <multiplayer/radio/Codec.hpp>
#include <multiplayer/session/Sharing.hpp>

namespace multiplayer::radio
{
    /// Playback capture uses a separate Opus stream. It never opens or gates the microphone.
    class ScreenSound final : public foundry::host::platform::AudioSource
    {
    public:
        /// @param output Host that owns the device through worker shutdown.
        explicit ScreenSound(const foundry::host::platform::AudioOutput* output);
        /// Wake and join the codec thread before releasing any sample storage.
        ~ScreenSound();

        /// @param channel Current room's media transport.
        /// @param capture Consented local playback source.
        /// @param send Current publishing grant, or zero while nobody requested audio.
        /// @param receive Remote source and grant identity, zero when unsubscribed.
        /// @param level Listener's current per-player gain.
        void Update(session::Sharing& channel, platform::ScreenShare& capture, std::uint64_t send, std::uint64_t receive, float level);
        /// Retire the current capture interval, even on an immediate resubscription.
        void StopSending() noexcept;
        /// Invalidate queued playback on leaving or switching, even before the next tick.
        void Silence() noexcept;

    private:
        /// @tparam T Packet or PCM block.
        template <class T>
        struct Tagged
        {
            std::uint64_t ID; ///< Capture or subscription identity at enqueue.
            T Data;           ///< Payload retained until one consumer takes it.
        };

        /// @param stop Cooperative shutdown for all codec and device resources.
        void Run(std::stop_token stop);
        /// @param frames Interleaved stereo samples.
        /// @param channels Channels per output frame.
        void Render(std::span<float> frames, std::uint32_t channels) noexcept override;
        /// Notify the codec worker of a mode or packet change.
        void Wake() noexcept;

        const foundry::host::platform::AudioOutput* host; ///< Lifetime exceeds the entire session.
        AudioQueue<Tagged<Block>, 8> captureQueue;        ///< Consented loopback to encoder.
        AudioQueue<Tagged<protocol::Voice>, 8> outbound;  ///< Encoder to network.
        AudioQueue<Tagged<protocol::Voice>, 8> inbound;   ///< Network to decoder.
        AudioQueue<Tagged<Block>, 2> decoded;             ///< Decoder to audio callback.
        std::uint64_t interval = 0;                       ///< Title-thread tag, distinct on each track start.
        std::uint64_t sender = 0;                         ///< Participant and stream associated with the active send tag.
        std::uint64_t source = 0;                         ///< Participant and stream associated with the active receive tag.
        std::atomic<std::uint64_t> sending = 0;           ///< Local grant with active listeners.
        std::atomic<std::uint64_t> listening = 0;         ///< Selected remote grant.
        std::atomic<float> gain = 0.f;                    ///< Immediate mute without changing the microphone.
        std::atomic<unsigned> changes = 0;                ///< Avoid a polling worker while idle.
        Tagged<Block> current = {};                       ///< Partially played frame owned by the device.
        std::size_t cursor = protocol::Voice::Samples;    ///< Next sample within current.
        std::jthread thread;                              ///< Owns the independent Opus states and output stream.
    };
}
