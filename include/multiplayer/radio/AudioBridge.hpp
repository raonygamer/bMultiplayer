#pragma once

#include <foundry/host/apu/Mixer.hpp>
#include <multiplayer/radio/Acoustics.hpp>
#include <multiplayer/radio/AudioQueue.hpp>

#include <foundry/host/platform/AudioInput.hpp>
#include <foundry/host/platform/AudioOutput.hpp>

namespace multiplayer::radio
{
    /// Adapts variable device buffers to the codec clock. Neither callback runs a codec or takes a lock.
    class AudioBridge final : public foundry::host::platform::AudioSink, public foundry::host::platform::AudioSource, public foundry::host::apu::AuxiliarySource
    {
    public:
        /// @param samples Arbitrary-length mono input from the recording device.
        void Record(std::span<const float> samples) noexcept override;
        /// @param frames Stereo frames requested by the live playback stream.
        /// @param channels Two on the independent audio stream.
        void Render(std::span<float> frames, std::uint32_t channels) noexcept override;
        /// @param speakers Front and rear contributions added before downmixing.
        /// @param room Shared listener reverb send.
        void Mix(std::span<float> speakers, std::span<float> room) noexcept override;
        /// Called only after the recording device has stopped.
        void ClearCapture() noexcept;
        /// Called only after the output device has stopped.
        void ClearPlayback() noexcept;

        AudioQueue<Block, 4> Input;         ///< Microphone to encoder.
        AudioQueue<OutputBlock, 1> Output;  ///< Decoders to playback device.
        std::atomic<unsigned> Revision = 0; ///< Title thread invalidates buffered audio on a mute or leave.
        std::atomic<SeatMask> Speakers = 0; ///< Audible in the most recent device callback.
        std::atomic<SeatMask> Direct = 0;   ///< Active talkers inside local range.

    private:
        /// @param frames Stereo or 5.1 speakers.
        /// @param send Empty for standalone playback, otherwise the mixer's room input.
        void Play(std::span<float> frames, std::span<float> send) noexcept;
        Block recording{};                             ///< Incomplete frame, owned by the capture device.
        std::size_t filled = 0;                        ///< Samples in recording.
        OutputBlock playing;                           ///< Partially consumed block, owned by the playback device.
        std::size_t offset = protocol::Voice::Samples; ///< Next sample in playing.
    };
}
