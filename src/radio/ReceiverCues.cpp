#include <multiplayer/radio/ReceiverCues.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::radio
{
    namespace
    {
        /// Each speech page contains 862 seekable millisecond frames followed by six padding bytes.
        struct Section
        {
            unsigned Page;           ///< 16 KiB page within the bank.
            unsigned Millisecond;    ///< First 19-byte mono frame within that page.
            std::uint64_t Signature; ///< FNV-1a of just the voice-free window.
        };

        /// Treneska speech entries 21 and 5 before speech, 8 and 2 after it.
        constexpr Section KeyDown[] = { { 166, 0, 0x8854081cf7185738ULL }, { 24, 350, 0x8def8d3d0aa4e2f3ULL } };
        constexpr Section KeyUp[] = { { 50, 136, 0x917296e04747b8d9ULL }, { 11, 270, 0x3601cbfb4eb0e0b9ULL } };

        /// @param source One complete 32 kHz mono XAS frame.
        /// @param pcm Two predictors followed by thirty reconstructed samples.
        void Decode(const std::uint8_t* source, float* pcm) noexcept
        {
            constexpr float Previous[] = { 0.f, 240.f / 256, 460.f / 256, 392.f / 256 };
            constexpr float Earlier[] = { 0.f, 0.f, -208.f / 256, -220.f / 256 };
            const auto predictor = source[0] & 3;
            const float step = .125f / (1 << (source[2] & 15));
            for (unsigned i = 0; i < 2; ++i)
            {
                const int word = (source[2 * i + 1] << 8) | (source[2 * i] & 0xf0);
                pcm[i] = static_cast<float>((word ^ 0x8000) - 0x8000) / 32768.f;
            }
            for (unsigned i = 2; i < 32; ++i)
            {
                const int value = (source[3 + i / 2] >> (i % 2 ? 0 : 4)) & 15;
                pcm[i] = pcm[i - 1] * Previous[predictor] + pcm[i - 2] * Earlier[predictor] + ((value ^ 8) - 8) * step;
            }
        }

        /// @param bank Mounted speech bank.
        /// @param section Known nonverbal portion of a transmission.
        /// @param frames Duration in milliseconds.
        /// @return Decoded receiver sound or silence for truncated, localized or replaced material.
        std::vector<float> ReadCue(std::span<const std::byte> bank, Section section, unsigned frames)
        {
            static_assert(protocol::Voice::Rate == 48000);
            const auto offset = section.Page * 16384u + section.Millisecond * 19u;
            if (offset > bank.size() || frames * 19 > bank.size() - offset)
                return {};
            const auto window = bank.subspan(offset, frames * 19);
            std::uint64_t hash = 14695981039346656037ULL;
            for (const auto value : window)
                hash = (hash ^ std::to_integer<std::uint8_t>(value)) * 1099511628211ULL;
            if (hash != section.Signature)
                return {};

            // Interpolate across frame boundaries as well as inside each frame.
            const auto* data = reinterpret_cast<const std::uint8_t*>(window.data());
            std::vector<float> samples(frames * 48);
            auto output = std::span(samples);
            float previous = 0.f;
            for (std::size_t i = 0; i < frames; ++i)
            {
                float pcm[32];
                Decode(data + i * 19, pcm);
                for (unsigned j = 0; j < 32; j += 2)
                {
                    output[0] = std::lerp(previous, pcm[j], 1.f / 3);
                    output[1] = pcm[j];
                    output[2] = std::lerp(pcm[j], pcm[j + 1], 2.f / 3);
                    previous = pcm[j + 1];
                    output = output.subspan(3);
                }
            }
            // Keep the crackle, taper only the edges that were cut from longer recordings.
            for (std::size_t i = 0; i < samples.size(); ++i)
            {
                const float fade = std::min({ 1.f, i / 96.f, (samples.size() - 1 - i) / 240.f });
                samples[i] *= .14f * fade;
            }
            return samples;
        }
    }

    ReceiverCues ReceiverCues::Read(std::span<const std::byte> bank)
    {
        ReceiverCues cues;
        for (unsigned i = 0; i < cues.Starts.size(); ++i)
        {
            cues.Starts[i] = ReadCue(bank, KeyDown[i], 180);
            cues.Ends[i] = ReadCue(bank, KeyUp[i], 360);
        }
        return cues;
    }

    std::span<const float> ReceiverCues::Get(unsigned burst, bool closing) const noexcept
    {
        const auto& takes = closing ? Ends : Starts;
        const auto first = burst % takes.size();
        return takes[first].empty() ? takes[1 - first] : takes[first];
    }
}
