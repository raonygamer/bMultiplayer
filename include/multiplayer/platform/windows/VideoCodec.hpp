#pragma once

#include <multiplayer/platform/ScreenSource.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <d3d11.h>
#include <winrt/base.h>

/// Windows graphics and media services used only on the selected share's worker.
namespace multiplayer::platform::windows
{
    /// Pairs COM initialization with release after the thread's final WinRT object.
    class Apartment final
    {
    public:
        /// @param type STA for a picker, MTA for a decoder or a probe.
        explicit Apartment(winrt::apartment_type type = winrt::apartment_type::multi_threaded)
        {
            winrt::init_apartment(type);
        }

        /// Balance the initialization on the owning thread.
        ~Apartment()
        {
            winrt::uninit_apartment();
        }

        Apartment(const Apartment&) = delete;
        Apartment& operator=(const Apartment&) = delete;
    };

    /// Media Foundation encoder accepting textures from the consented frame pool.
    class VideoCodec final
    {
    public:
        /// @return System codec availability without opening a capture device.
        static ScreenFeatures Probe();

        /// @param sink Destination for one bounded stream.
        explicit VideoCodec(ScreenSource& sink);

        /// Release the codec before shutting down Media Foundation.
        ~VideoCodec();

        /// @return Borrowed device required by the capture frame pool.
        ID3D11Device* GetDevice() const noexcept;

        /// Drain available output without blocking for a hardware encoder event.
        void Pump();

        /// @param frame Captured BGRA texture.
        /// @param width Visible width, excluding resize padding.
        /// @param height Visible height, excluding resize padding.
        /// @param refresh Request a new independently decodable frame.
        /// @return False if the frame must be retried after encoder backpressure.
        bool Submit(ID3D11Texture2D* frame, unsigned width, unsigned height, bool refresh);

    private:
        /// Native services with worker-thread lifetime.
        struct Stream;
        std::unique_ptr<Stream> stream; ///< Holds the device and negotiated transform.
    };
}
