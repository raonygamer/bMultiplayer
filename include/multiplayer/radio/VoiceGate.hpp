#pragma once

#include <multiplayer/radio/Codec.hpp>

namespace multiplayer::radio
{
    /// How the local user authorizes microphone access.
    enum class Mode
    {
        PushToTalk,    ///< Record only while the binding is held.
        VoiceActivity, ///< Transmit above the configured threshold while local focus policy allows capture.
        ListenOnly     ///< Never request microphone access.
    };

    /// Local preferences. No room property can enable a microphone.
    struct Preferences
    {
        Mode Input = Mode::PushToTalk; ///< Explicit press by default.
        float Threshold = .01f;        ///< Linear RMS threshold at -40 dBFS.
        float Gain = 1.f;              ///< Microphone amplitude before detection.
        float Volume = 1.f;            ///< Playback amplitude.
        float Distance = 50.f;         ///< Switch to radio beyond this many metres.
        float Reverb = .65f;           ///< Fraction sent to the current listener environment.
        bool Colour = true;            ///< Mild filtering and key noise for distant calls only.
    };

    /// RMS trigger with pre-roll, a lower closing threshold and a speech hangover.
    class MULTIPLAYER_API VoiceGate
    {
    public:
        /// @param input Current device frame.
        /// @param options Local gain, input mode and threshold.
        /// @return Frames to encode, in order. Valid up to the next call.
        std::span<const Block> Process(const Block& input, const Preferences& options) noexcept;
        /// Discard all pending speech on focus, permission or session changes.
        void Reset() noexcept;

        /// @return Whether the last block opened or sustained the gate.
        bool IsOpen() const noexcept
        {
            return hold != 0;
        }

    private:
        std::array<Block, 3> history{}; ///< At most 40 ms before the triggering frame.
        Mode mode = Mode::ListenOnly;   ///< Previous permission for retained audio.
        float gain = 0;                 ///< Previous microphone gain.
        float threshold = 0;            ///< Previous trigger level, before hysteresis.
        unsigned saved = 0;             ///< Pending pre-roll blocks.
        unsigned hold = 0;              ///< Remaining 20 ms periods before closing.
    };
}
