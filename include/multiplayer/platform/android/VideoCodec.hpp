#pragma once

#include <multiplayer/platform/ScreenSource.hpp>

struct ANativeWindow;

/// Android surface input and playback.
namespace multiplayer::platform::android
{
    /// An encoder receives images directly from a MediaProjection virtual display.
    class VideoEncoder
    {
    public:
        /// @return Installed AVC codec capabilities independent of user permissions.
        static ScreenFeatures Probe();
        /// @param quality Canvas and encoding target.
        /// @param first First candidate to consider, advanced on each attempt.
        /// @return Hardware encoder where possible, then software, or null if unsupported.
        static std::unique_ptr<VideoEncoder> Open(ShareQuality quality, std::size_t& first);

        /// Stop encoding and release the surface.
        virtual ~VideoEncoder() = default;
        /// @return Borrowed projection surface until the encoder closes.
        virtual ANativeWindow* GetSurface() const noexcept = 0;
        /// @return Static encoder label.
        virtual const char* GetName() const noexcept = 0;
        /// @param owner Stream receiving the compressed media, also provides keyframe requests.
        /// @return True if the encoder can continue. A failed implementation may be replaced.
        virtual bool Poll(ScreenSource& owner) = 0;
    };
}
