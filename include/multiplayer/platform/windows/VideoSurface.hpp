#pragma once

#include <multiplayer/platform/windows/VideoCodec.hpp>

namespace multiplayer::platform::windows
{
    /// One encoder's or decoder's conversion resources, reused until the source size changes.
    class VideoSurface final
    {
    public:
        /// @param format Negotiated canvas and frame rate.
        explicit VideoSurface(ShareQuality format);

        /// @return D3D11 device for the frame pool and Media Foundation device manager.
        ID3D11Device* GetDevice() const noexcept
        {
            return device.get();
        }

        /// Scale and letterbox directly into an allocator-owned NV12 encoder texture.
        /// @param source BGRA capture surface.
        /// @param width Visible source width.
        /// @param height Visible source height.
        /// @param destination Negotiated NV12 encoder surface.
        /// @param slice Output array index.
        void Encode(ID3D11Texture2D* source, unsigned width, unsigned height, ID3D11Texture2D* destination, unsigned slice);

        /// Prepare a system-memory encoder sample, preferring GPU scaling before readback.
        /// @param source BGRA capture surface.
        /// @param width Visible source width.
        /// @param height Visible source height.
        /// @param nv12 Writable, tightly packed luma plane followed by interleaved chroma.
        void Encode(ID3D11Texture2D* source, unsigned width, unsigned height, std::span<BYTE> nv12);

        /// Convert a hardware-decoded frame to the viewer's BGRA canvas.
        /// @param source Decoder-owned NV12 texture.
        /// @param slice Input slice in the decoder's surface array.
        /// @param bgra Reusable output storage.
        void Decode(ID3D11Texture2D* source, unsigned slice, std::vector<std::byte>& bgra);

        /// Convert a software decoder's NV12 image.
        /// @param nv12 Source with optional bottom padding and row stride.
        /// @param stride Bytes per row.
        /// @param rows Rows in the uncropped luma plane.
        /// @param bgra Reusable output storage.
        void Decode(std::span<const BYTE> nv12, unsigned stride, unsigned rows, std::vector<std::byte>& bgra) const;

    private:
        /// @param width Full input allocation width.
        /// @param height Full input allocation height.
        /// @param encoding Convert RGB to limited-range NV12 for a sender, or invert it for a viewer.
        void Prepare(unsigned width, unsigned height, bool encoding);

        /// @param format Output format for a transfer through system memory.
        /// @return Reusable canvas-sized render target.
        ID3D11Texture2D* Target(DXGI_FORMAT format);

        /// @param source Native capture or decoder texture.
        /// @param slice Source array index.
        /// @param width Visible source width.
        /// @param height Visible source height.
        /// @param destination Canvas-sized output surface.
        /// @param index Target array index.
        void Convert(ID3D11Texture2D* source, unsigned slice, unsigned width, unsigned height, ID3D11Texture2D* destination, unsigned index);

        /// @param source Texture with a complete frame.
        /// @param slice Array index of the desired image.
        /// @return Mapped staging data. Caller must unmap before reuse.
        D3D11_MAPPED_SUBRESOURCE Read(ID3D11Texture2D* source, unsigned slice);

        ShareQuality quality;                                           ///< Fixed dimensions and rate of this stream.
        winrt::com_ptr<ID3D11Device> device;                            ///< Shared between capture and media processing only.
        winrt::com_ptr<ID3D11DeviceContext> context;                    ///< Immediate copy and conversion context.
        winrt::com_ptr<ID3D11VideoDevice> video;                        ///< Optional fixed-function scaling.
        winrt::com_ptr<ID3D11VideoContext> commands;                    ///< Processor operations on the same device.
        winrt::com_ptr<ID3D11VideoProcessorEnumerator> implementations; ///< Matching input and output configurations.
        winrt::com_ptr<ID3D11VideoProcessor> processor;                 ///< Recreated only on source resize.
        winrt::com_ptr<ID3D11Texture2D> target;                         ///< Converted output when a readback is required.
        winrt::com_ptr<ID3D11Texture2D> staging;                        ///< CPU-visible copy, normally at the stream resolution.
        unsigned sourceWidth = 0;                                       ///< Width of the active processor's input.
        unsigned sourceHeight = 0;                                      ///< Height of the active processor's input.
        bool software = false;                                          ///< Conversion unavailable for this device or format.
    };
}
