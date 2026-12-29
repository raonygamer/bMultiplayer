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

    /// Codec state for one admitted participant.
    struct Receiver::State
    {
        OpusDecoder* Handle = opus_decoder_create(Voice::Rate, 1, nullptr); ///< Decoder for this talker.

        /// Releases the decoder.
        ~State()
        {
            if (Handle)
                opus_decoder_destroy(Handle);
        }

        /// Clears codec history between transmissions.
        void Reset() noexcept
        {
            if (Handle)
                opus_decoder_ctl(Handle, OPUS_RESET_STATE);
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
                losses = present ? 0 : losses + 1;
                playing = true;
                consumed = true;
                floor = serial;
                return present ? Signal::Voice : Signal::Repaired;
            }
            samples.fill(0);
        }

        const bool release = playing;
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
