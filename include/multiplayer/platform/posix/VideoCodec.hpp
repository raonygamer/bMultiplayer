#pragma once

#include <multiplayer/platform/ScreenSource.hpp>

namespace multiplayer::platform::posix
{
    /// CPU-readable four-byte pixels negotiated on the portal connection. The last byte is ignored.
    struct Surface
    {
        const std::uint8_t* Data = nullptr; ///< First selected pixel, valid only until the source buffer is returned.
        int Width = 0;                      ///< Crop width in pixels.
        int Height = 0;                     ///< Crop height in pixels.
        int Stride = 0;                     ///< Byte pitch.
        bool BlueFirst = true;              ///< BGRA or BGRx, otherwise RGBA or RGBx.
    };

    /// Encoder with a reusable downscaled picture. The original desktop buffer is never retained.
    class MULTIPLAYER_API VideoEncoder
    {
    public:
        /// @return Codec support without touching any user devices or source.
        static ScreenFeatures Probe();
        /// @param quality Selected canvas and frame rate.
        /// @return Hardware where available, then a low-delay CPU encoder, or null.
        static std::unique_ptr<VideoEncoder> Open(ShareQuality quality);
        /// Close the encoder and any retained hardware frames.
        virtual ~VideoEncoder() = default;
        /// @return Static label for the active encoder.
        virtual const char* GetName() const noexcept = 0;
        /// @param surface A selected crop, or null to retransmit the last image for late joiners.
        /// @param key Force an IDR with parameter sets.
        /// @param packet One Annex B access unit, empty on buffering.
        /// @param independent True for an IDR with parameter sets.
        /// @return False on unrecoverable codec failure.
        virtual bool Encode(const Surface* surface, bool key, std::vector<std::byte>& packet, bool& independent) = 0;
    };
}
