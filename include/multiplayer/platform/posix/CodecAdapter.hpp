#pragma once

#include <multiplayer/platform/posix/VideoCodec.hpp>

namespace multiplayer::platform::posix
{
    /// Native entry points for one matched group of system FFmpeg libraries.
    /// No FFmpeg types cross this interface, including during destruction.
    struct CodecAdapter
    {
        std::unique_ptr<VideoEncoder> (*Encode)(ShareQuality) = nullptr; ///< Available H.264 encoder factory.
        std::unique_ptr<VideoDecoder> (*Decode)(ShareQuality) = nullptr; ///< Available H.264 decoder factory.
    };

    /// @tparam Major Exact libavcodec header and shared library ABI.
    /// @return Empty factories if any of the matching system libraries is unavailable.
    template <int Major>
    CodecAdapter LoadCodec();
}
