#include <multiplayer/platform/posix/CodecAdapter.hpp>

namespace multiplayer::platform
{
    namespace
    {
        /// @return Factories for the newest installed, compatible system ABI in each direction.
        posix::CodecAdapter Select()
        {
            constexpr posix::CodecAdapter (*Candidates[])() = { MULTIPLAYER_CODEC_ADAPTERS };
            posix::CodecAdapter result;
            for (auto load : Candidates)
            {
                const auto available = load();
                if (!result.Encode)
                    result.Encode = available.Encode;
                if (!result.Decode)
                    result.Decode = available.Decode;
                if (result.Encode && result.Decode)
                    break;
            }
            return result;
        }

        /// @return Lazily resolved native factories. All discovery happens on the probe worker.
        const posix::CodecAdapter& Adapter()
        {
            static const auto Active = Select();
            return Active;
        }
    }

    ScreenFeatures posix::VideoEncoder::Probe()
    {
        const auto& selected = Adapter();
        return { selected.Encode != nullptr, selected.Decode != nullptr, ShareAudio::Unavailable };
    }

    std::unique_ptr<posix::VideoEncoder> posix::VideoEncoder::Open(ShareQuality quality)
    {
        if (!quality.IsValid() || !Adapter().Encode)
            return {};
        return Adapter().Encode(quality);
    }

    std::unique_ptr<VideoDecoder> VideoDecoder::Open(ShareQuality quality)
    {
        if (!quality.IsValid() || !Adapter().Decode)
            return {};
        return Adapter().Decode(quality);
    }
}
