#include <multiplayer/radio/Codec.hpp>

#include <multiplayer/protocol/Packet.hpp>

#include <opus.h>

#include <algorithm>
#include <cmath>
#include <utility>

namespace multiplayer::radio
{
    using protocol::IsNewer;
    using protocol::Voice;

    /// One decoder and one receiver filter. No samples from the game's speech are stored.
    struct Receiver::State
    {
        OpusDecoder* Handle = opus_decoder_create(Voice::Rate, 1, nullptr); ///< Decoder for this talker.
        float low = 0;                                                      ///< Low-frequency rejection.
        float mid = 0;                                                      ///< First low-pass stage.
        float high = 0;                                                     ///< Second low-pass stage.
        float peak = 0;                                                     ///< Slowly released peak for level control.
        std::uint32_t noise = 51497;                                        ///< Private squelch source.

        /// Releases the decoder.
        ~State()
        {
            if (Handle)
                opus_decoder_destroy(Handle);
        }

        /// Clears codec history and the radio filter between transmissions.
        void Reset() noexcept
        {
            if (Handle)
                opus_decoder_ctl(Handle, OPUS_RESET_STATE);
            low = mid = high = peak = 0;
        }

        /// @param samples Decoded voice or silence at key release.
        /// @param key First block after the microphone opens.
        /// @param release Short tail after the last voice packet.
        void Filter(Block& samples, bool key, bool release) noexcept
        {
            float hiss = release ? 0.096f : key ? 0.062f
                                                : 0.0016f;
            const float sustain = release ? 0.f : 0.0016f;
            for (float& sample : samples)
            {
                noise = noise * 1664525u + 1013904223u;
                const float white = static_cast<float>(noise >> 8) * (1.f / 8388608.f) - 1.f;
                const float input = std::isfinite(sample) ? std::clamp(sample, -1.f, 1.f) : 0.f;
                peak = std::max(std::abs(input), peak * 0.99975f);
                const float mixed = input * (0.36f / (0.18f + peak)) + white * hiss;
                hiss += (sustain - hiss) * 0.004f;
                // One pole at 300 Hz and two near 5.4 kHz, at the fixed 48 kHz device rate.
                low += 0.03851f * (mixed - low);
                mid += 0.5068f * (mixed - low - mid);
                high += 0.5068f * (mid - high);
                sample = high;
            }
        }
    };

    Receiver::Receiver() :
        state(std::make_unique<State>())
    {
    }

    Receiver::~Receiver() = default;

    void Receiver::Reset() noexcept
    {
        packets.fill({});
        consumed = buffering = playing = false;
        losses = lead = 0;
        state->Reset();
    }

    void Receiver::Push(const Voice& frame) noexcept
    {
        if (!state->Handle || !Voice::Valid(frame.Payload()) || (consumed && !IsNewer(frame.Serial, floor)))
            return;
        if (buffering && IsNewer(next, frame.Serial))
        {
            if (playing || next - frame.Serial >= packets.size())
                return;
            next = frame.Serial;
        }
        if (!buffering || frame.Serial - next >= packets.size())
        {
            // After a stall skip to live audio. No unbounded backlog and no burst of old speech.
            Reset();
            buffering = true;
            next = frame.Serial;
            // Reserve one device block ahead of the decoder plus two for a
            // 30 Hz game tick at each end of the link.
            lead = 3;
        }
        packets[frame.Serial % packets.size()] = frame;
    }

    Signal Receiver::Render(Block& samples) noexcept
    {
        samples.fill(0);
        if (!buffering)
            return Signal::Quiet;
        if (lead)
        {
            --lead;
            return Signal::Quiet;
        }

        const auto serial = next++;
        const auto frame = std::exchange(packets[serial % packets.size()], {});
        const bool present = frame && frame->Serial == serial;
        const bool stop = present && frame->Size == 1;
        const auto& following = packets[next % packets.size()];
        const bool repair = !present && following && following->Serial == next && following->Size > 1;
        if (!stop && (present || (playing && losses < 2)))
        {
            const auto payload = present ? frame->Payload() : repair ? following->Payload()
                                                                     : Bytes{};
            const int result = opus_decode_float(state->Handle, payload.data(), static_cast<int>(payload.size()), samples.data(), Voice::Samples, repair);
            if (result == static_cast<int>(Voice::Samples))
            {
                state->Filter(samples, !playing, false);
                losses = present ? 0 : losses + 1;
                playing = true;
                consumed = true;
                floor = serial;
                return present ? Signal::Voice : Signal::Repaired;
            }
            samples.fill(0);
        }

        const bool release = playing;
        if (release)
            state->Filter(samples, false, true);
        state->Reset();
        playing = buffering = false;
        losses = 0;
        if (present)
        {
            floor = serial;
            consumed = true;
        }
        // A quickly re-keyed microphone may already have another burst in the buffer.
        for (std::size_t i = 0; i < packets.size(); ++i)
        {
            const auto& pending = packets[(next + i) % packets.size()];
            if (pending && pending->Serial == next + i)
            {
                next = pending->Serial;
                buffering = true;
                break;
            }
        }
        return release ? Signal::Release : Signal::Quiet;
    }
}
