#include <multiplayer/radio/Codec.hpp>

#include <opus.h>

namespace multiplayer::radio
{
    using protocol::Voice;

    /// The codec stays private to this shared library.
    struct Encoder::State
    {
        OpusEncoder* Handle = nullptr; ///< One independent mono stream.

        /// Releases the encoder including on partial initialization.
        ~State()
        {
            if (Handle)
                opus_encoder_destroy(Handle);
        }
    };

    Encoder::Encoder(Mode mode) :
        state(std::make_unique<State>())
    {
        const bool voice = mode == Mode::Microphone;
        auto*& encoder = state->Handle;
        encoder = opus_encoder_create(Voice::Rate, 1, voice ? OPUS_APPLICATION_VOIP : OPUS_APPLICATION_AUDIO, nullptr);
        if (!encoder || opus_encoder_ctl(encoder, OPUS_SET_BITRATE(voice ? 28000 : 36000)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_SIGNAL(voice ? OPUS_SIGNAL_VOICE : OPUS_AUTO)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_MAX_BANDWIDTH(OPUS_BANDWIDTH_FULLBAND)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_COMPLEXITY(5)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_PACKET_LOSS_PERC(10)) != OPUS_OK ||
            opus_encoder_ctl(encoder, OPUS_SET_INBAND_FEC(1)) != OPUS_OK)
            state.reset();
    }

    Encoder::~Encoder() = default;

    bool Encoder::IsReady() const noexcept
    {
        return state != nullptr;
    }

    std::optional<Voice> Encoder::Encode(const Block& samples) noexcept
    {
        if (!state)
            return {};
        Voice frame;
        const int bytes = opus_encode_float(state->Handle, samples.data(), Voice::Samples, frame.Data.data(), Voice::Limit);
        if (bytes <= 1)
            return {};
        frame.Size = static_cast<std::uint8_t>(bytes);
        if (!Voice::Valid(frame.Payload()))
            return {};
        frame.Serial = ++serial;
        active = true;
        return frame;
    }

    std::optional<Voice> Encoder::End() noexcept
    {
        if (!active)
            return {};
        active = false;
        opus_encoder_ctl(state->Handle, OPUS_RESET_STATE);
        return Voice{ ++serial };
    }
}
