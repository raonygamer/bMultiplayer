#pragma once

#include <multiplayer/platform/ScreenShare.hpp>

#include <string>

namespace multiplayer::platform::android
{
    /// One system-provided H.264 implementation, ordered by Android's preference within each class.
    struct Codec
    {
        /// @return Installed AVC codecs. Try hardware, then the device's software fallback.
        static std::span<const Codec> GetAvailable();
        std::string Name;      ///< Exact component name for MediaCodec.
        bool Encode = false;   ///< True for a compressor.
        bool Hardware = false; ///< Android reports a hardware-accelerated codec.
    };
}
