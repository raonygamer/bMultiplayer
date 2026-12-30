#pragma once

#include <multiplayer/platform/ScreenShare.hpp>

#include <cstdint>

namespace multiplayer::platform::android
{
    /// A borrowed plane, including allocation and stride metadata for validating the visible crop.
    struct Plane
    {
        const std::uint8_t* Data = nullptr; ///< First visible pixel.
        std::size_t Size = 0;               ///< Remaining mapped bytes.
        int Row = 0;                        ///< Pitch between rows in bytes.
        int Pixel = 0;                      ///< Pitch between adjacent samples.
    };

    /// YUV420 decoder output. Both interleaved chroma orders and planar chroma are accepted.
    struct VideoPlanes
    {
        Plane Luma;        ///< Full-size luma plane.
        Plane Blue;        ///< Cb samples at half resolution.
        Plane Red;         ///< Cr samples at half resolution.
        bool HD = false;   ///< BT.709 instead of BT.601.
        bool Full = false; ///< Full digital range instead of studio levels.

        /// @param quality Expected canvas, with width divisible by sixteen and even height.
        /// @param bgra Receives tightly packed opaque pixels for the existing native image uploader.
        /// @return False if the platform produced unsupported strides or a truncated image.
        bool Convert(ShareQuality quality, std::vector<std::byte>& bgra) const;
    };
}
