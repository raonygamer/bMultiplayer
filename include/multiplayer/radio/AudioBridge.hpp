#pragma once

#include <multiplayer/radio/AudioQueue.hpp>
#include <multiplayer/radio/Codec.hpp>

#include <foundry/host/platform/AudioInput.hpp>
#include <foundry/host/platform/AudioOutput.hpp>

namespace multiplayer::radio
{
    /// Adapts variable device buffers to the codec clock. Neither callback runs a codec or takes a lock.
    class AudioBridge final : public foundry::host::platform::AudioSink, public foundry::host::platform::AudioSource
    {
    public:
        /// @param samples Arbitrary-length mono input from the recording device.
        void Record(std::span<const float> samples) noexcept override;
        /// @param frames Stereo frames requested by the live playback stream.
        /// @param channels Two on the independent audio stream.
        void Render(std::span<float> frames, std::uint32_t channels) noexcept override;
        /// Called only after the recording device has stopped.
        void ClearCapture() noexcept;
        /// Called only after the output device has stopped.
        void ClearPlayback() noexcept;

        /// One mixed speaker block, invalidated immediately on a participant or mute change.
        struct Mix
        {
            Block Samples{};       ///< Final mono mix for this frame.
            unsigned Revision = 0; ///< Which listeners were enabled at mix time.
            SeatMask Active = 0;   ///< Talkers actually heard.
        };

        AudioQueue<Block, 4> Input;         ///< Microphone to encoder.
        AudioQueue<Mix, 1> Output;          ///< Decoders to playback device.
        std::atomic<unsigned> Revision = 0; ///< Title thread invalidates buffered audio on a mute or leave.
        std::atomic<SeatMask> Speakers = 0; ///< Audible in the most recent device callback.

    private:
        Block recording{};                             ///< Incomplete frame, owned by the capture device.
        std::size_t filled = 0;                        ///< Samples in recording.
        Mix playing;                                   ///< Partially consumed block, owned by the playback device.
        std::size_t offset = protocol::Voice::Samples; ///< Next sample in playing.
    };
}
