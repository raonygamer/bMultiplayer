#include <multiplayer/platform/windows/VideoSurface.hpp>

#include <d3d11_4.h>

#include <algorithm>
#include <cstring>

namespace multiplayer::platform::windows
{
    namespace
    {
        using winrt::check_hresult;

        /// Fit the whole surface into the chosen canvas. Chroma samples span two pixels in each axis.
        /// @param quality Negotiated output.
        /// @param width Visible source width.
        /// @param height Visible source height.
        /// @return An even, centred rectangle.
        RECT Fit(ShareQuality quality, unsigned width, unsigned height)
        {
            if (!width || !height || width > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION || height > D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
                winrt::throw_hresult(E_INVALIDARG);
            const int w = std::max(2, std::min(quality.Width, quality.Height * static_cast<int>(width) / static_cast<int>(height)) & ~1);
            const int h = std::max(2, std::min(quality.Height, quality.Width * static_cast<int>(height) / static_cast<int>(width)) & ~1);
            const int x = ((quality.Width - w) / 2) & ~1;
            const int y = ((quality.Height - h) / 2) & ~1;
            return { x, y, x + w, y + h };
        }

        /// Convert a BGRA staging texture on systems without a compatible video processor.
        /// @param quality Output format.
        /// @param image Mapped source.
        /// @param width Visible source width.
        /// @param height Visible source height.
        /// @param nv12 Two contiguous limited-range BT.601 planes.
        void Downsample(ShareQuality quality, const D3D11_MAPPED_SUBRESOURCE& image, unsigned width, unsigned height, std::span<BYTE> nv12)
        {
            const auto rect = Fit(quality, width, height);
            const auto area = quality.Width * quality.Height;
            auto* y = nv12.data();
            auto* uv = y + area;
            if (rect.right - rect.left != quality.Width || rect.bottom - rect.top != quality.Height)
            {
                std::memset(y, 16, area);
                std::memset(uv, 128, area / 2);
            }
            const auto dx = (static_cast<std::uint64_t>(width) << 16) / (rect.right - rect.left);
            const auto dy = (static_cast<std::uint64_t>(height) << 16) / (rect.bottom - rect.top);
            for (LONG row = rect.top; row < rect.bottom; row += 2)
            {
                const auto sy = (row - rect.top) * dy + dy / 2;
                const auto* first = static_cast<const BYTE*>(image.pData) + (sy >> 16) * image.RowPitch;
                const auto* second = static_cast<const BYTE*>(image.pData) + ((sy + dy) >> 16) * image.RowPitch;
                auto sx = dx / 2;
                for (LONG x = rect.left; x < rect.right; x += 2, sx += 2 * dx)
                {
                    int red = 0, green = 0, blue = 0;
                    const auto pixel = [&](const BYTE* color, int index)
                    {
                        red += color[2];
                        green += color[1];
                        blue += color[0];
                        y[index] = static_cast<BYTE>(16 + ((66 * color[2] + 129 * color[1] + 25 * color[0] + 128) >> 8));
                    };
                    const auto a = 4 * (sx >> 16);
                    const auto b = 4 * ((sx + dx) >> 16);
                    const int index = row * quality.Width + x;
                    pixel(first + a, index);
                    pixel(first + b, index + 1);
                    pixel(second + a, index + quality.Width);
                    pixel(second + b, index + quality.Width + 1);
                    const int offset = row / 2 * quality.Width + x;
                    uv[offset] = static_cast<BYTE>(128 + ((-38 * red - 74 * green + 112 * blue + 512) >> 10));
                    uv[offset + 1] = static_cast<BYTE>(128 + ((112 * red - 94 * green - 18 * blue + 512) >> 10));
                }
            }
        }
    }

    VideoSurface::VideoSurface(ShareQuality format) :
        quality(format)
    {
        const auto open = [&](D3D_DRIVER_TYPE type, UINT extra)
        {
            return D3D11CreateDevice(nullptr, type, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT | extra, nullptr, 0, D3D11_SDK_VERSION, device.put(), nullptr, context.put());
        };
        if (FAILED(open(D3D_DRIVER_TYPE_HARDWARE, D3D11_CREATE_DEVICE_VIDEO_SUPPORT)) && FAILED(open(D3D_DRIVER_TYPE_HARDWARE, 0)))
            check_hresult(open(D3D_DRIVER_TYPE_WARP, 0));
        if (const auto threads = context.try_as<ID3D11Multithread>())
            threads->SetMultithreadProtected(TRUE);
        video = device.try_as<ID3D11VideoDevice>();
        commands = context.try_as<ID3D11VideoContext>();
        software = !video || !commands;
    }

    void VideoSurface::Prepare(unsigned width, unsigned height, bool encoding)
    {
        if (processor && sourceWidth == width && sourceHeight == height)
            return;
        if (!commands || !video)
            winrt::throw_hresult(E_NOINTERFACE);
        processor = nullptr;
        implementations = nullptr;
        D3D11_VIDEO_PROCESSOR_CONTENT_DESC info{};
        info.InputFrameFormat = D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE;
        info.InputFrameRate = info.OutputFrameRate = { static_cast<UINT>(quality.Rate), 1 };
        info.InputWidth = width;
        info.InputHeight = height;
        info.OutputWidth = quality.Width;
        info.OutputHeight = quality.Height;
        info.Usage = D3D11_VIDEO_USAGE_PLAYBACK_NORMAL;
        check_hresult(video->CreateVideoProcessorEnumerator(&info, implementations.put()));
        check_hresult(video->CreateVideoProcessor(implementations.get(), 0, processor.put()));
        sourceWidth = width;
        sourceHeight = height;
        commands->VideoProcessorSetStreamFrameFormat(processor.get(), 0, D3D11_VIDEO_FRAME_FORMAT_PROGRESSIVE);
        commands->VideoProcessorSetStreamAutoProcessingMode(processor.get(), 0, FALSE);
        D3D11_VIDEO_COLOR black{};
        black.RGBA.A = 1.f;
        commands->VideoProcessorSetOutputBackgroundColor(processor.get(), FALSE, &black);
        D3D11_VIDEO_PROCESSOR_COLOR_SPACE rgb{}, yuv{};
        rgb.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_0_255;
        yuv.Nominal_Range = D3D11_VIDEO_PROCESSOR_NOMINAL_RANGE_16_235;
        commands->VideoProcessorSetStreamColorSpace(processor.get(), 0, encoding ? &rgb : &yuv);
        commands->VideoProcessorSetOutputColorSpace(processor.get(), encoding ? &yuv : &rgb);
    }

    ID3D11Texture2D* VideoSurface::Target(DXGI_FORMAT format)
    {
        if (!target)
        {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width = quality.Width;
            desc.Height = quality.Height;
            desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
            desc.Format = format;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            check_hresult(device->CreateTexture2D(&desc, nullptr, target.put()));
        }
        return target.get();
    }

    void VideoSurface::Convert(ID3D11Texture2D* source, unsigned slice, unsigned width, unsigned height, ID3D11Texture2D* destination, unsigned index)
    {
        D3D11_TEXTURE2D_DESC input{}, output{};
        source->GetDesc(&input);
        destination->GetDesc(&output);
        if (input.Width < width || input.Height < height || slice >= input.ArraySize || index >= output.ArraySize)
            winrt::throw_hresult(E_INVALIDARG);
        Prepare(input.Width, input.Height, output.Format == DXGI_FORMAT_NV12);
        D3D11_VIDEO_PROCESSOR_INPUT_VIEW_DESC in{};
        in.ViewDimension = D3D11_VPIV_DIMENSION_TEXTURE2D;
        in.Texture2D.ArraySlice = slice;
        winrt::com_ptr<ID3D11VideoProcessorInputView> read;
        check_hresult(video->CreateVideoProcessorInputView(source, implementations.get(), &in, read.put()));
        D3D11_VIDEO_PROCESSOR_OUTPUT_VIEW_DESC out{};
        if (output.ArraySize > 1)
        {
            out.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2DARRAY;
            out.Texture2DArray.FirstArraySlice = index;
            out.Texture2DArray.ArraySize = 1;
        }
        else
            out.ViewDimension = D3D11_VPOV_DIMENSION_TEXTURE2D;
        winrt::com_ptr<ID3D11VideoProcessorOutputView> write;
        check_hresult(video->CreateVideoProcessorOutputView(destination, implementations.get(), &out, write.put()));
        const RECT crop = { 0, 0, static_cast<LONG>(width), static_cast<LONG>(height) };
        const auto fit = Fit(quality, width, height);
        commands->VideoProcessorSetStreamSourceRect(processor.get(), 0, TRUE, &crop);
        commands->VideoProcessorSetStreamDestRect(processor.get(), 0, TRUE, &fit);
        D3D11_VIDEO_PROCESSOR_STREAM stream{};
        stream.Enable = TRUE;
        stream.pInputSurface = read.get();
        check_hresult(commands->VideoProcessorBlt(processor.get(), write.get(), 0, 1, &stream));
    }

    D3D11_MAPPED_SUBRESOURCE VideoSurface::Read(ID3D11Texture2D* source, unsigned slice)
    {
        D3D11_TEXTURE2D_DESC desc{}, previous{};
        source->GetDesc(&desc);
        if (slice >= desc.ArraySize)
            winrt::throw_hresult(E_INVALIDARG);
        if (staging)
            staging->GetDesc(&previous);
        if (!staging || previous.Width != desc.Width || previous.Height != desc.Height || previous.Format != desc.Format)
        {
            staging = nullptr;
            desc.MipLevels = desc.ArraySize = 1;
            desc.BindFlags = desc.MiscFlags = 0;
            desc.Usage = D3D11_USAGE_STAGING;
            desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
        }
        context->CopySubresourceRegion(staging.get(), 0, 0, 0, 0, source, slice, nullptr);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
        return mapped;
    }

    void VideoSurface::Encode(ID3D11Texture2D* source, unsigned width, unsigned height, ID3D11Texture2D* destination, unsigned slice)
    {
        Convert(source, 0, width, height, destination, slice);
    }

    void VideoSurface::Encode(ID3D11Texture2D* source, unsigned width, unsigned height, std::span<BYTE> nv12)
    {
        D3D11_TEXTURE2D_DESC desc;
        source->GetDesc(&desc);
        if (!width || !height || width > desc.Width || height > desc.Height || nv12.size() < static_cast<unsigned>(quality.Width * quality.Height * 3 / 2))
            winrt::throw_hresult(E_INVALIDARG);
        if (!software)
        {
            try
            {
                Convert(source, 0, width, height, Target(DXGI_FORMAT_NV12), 0);
                const auto image = Read(target.get(), 0);
                for (int y = 0; y < quality.Height * 3 / 2; ++y)
                    std::memcpy(nv12.data() + y * quality.Width, static_cast<const BYTE*>(image.pData) + y * image.RowPitch, quality.Width);
                context->Unmap(staging.get(), 0);
                return;
            }
            catch (const winrt::hresult_error&)
            {
                software = true;
            }
        }
        const auto image = Read(source, 0);
        Downsample(quality, image, width, height, nv12);
        context->Unmap(staging.get(), 0);
    }

    void VideoSurface::Decode(ID3D11Texture2D* source, unsigned slice, std::vector<std::byte>& bgra)
    {
        bgra.resize(quality.Width * quality.Height * 4);
        if (!software)
        {
            try
            {
                Convert(source, slice, quality.Width, quality.Height, Target(DXGI_FORMAT_B8G8R8A8_UNORM), 0);
                const auto image = Read(target.get(), 0);
                for (int y = 0; y < quality.Height; ++y)
                    std::memcpy(bgra.data() + y * quality.Width * 4, static_cast<const BYTE*>(image.pData) + y * image.RowPitch, quality.Width * 4);
                context->Unmap(staging.get(), 0);
                return;
            }
            catch (const winrt::hresult_error&)
            {
                software = true;
            }
        }
        D3D11_TEXTURE2D_DESC desc;
        source->GetDesc(&desc);
        if (desc.Format != DXGI_FORMAT_NV12 || desc.Width < static_cast<unsigned>(quality.Width) || desc.Height < static_cast<unsigned>(quality.Height))
            winrt::throw_hresult(E_INVALIDARG);
        const auto image = Read(source, slice);
        Decode({ static_cast<const BYTE*>(image.pData), image.RowPitch * desc.Height * 3 / 2 }, image.RowPitch, desc.Height, bgra);
        context->Unmap(staging.get(), 0);
    }

    void VideoSurface::Decode(std::span<const BYTE> nv12, unsigned stride, unsigned rows, std::vector<std::byte>& bgra) const
    {
        if (stride < static_cast<unsigned>(quality.Width) || rows < static_cast<unsigned>(quality.Height) || nv12.size() < static_cast<std::size_t>(stride) * (rows + quality.Height / 2))
            winrt::throw_hresult(E_INVALIDARG);
        bgra.resize(quality.Width * quality.Height * 4);
        const auto* uv = nv12.data() + static_cast<std::size_t>(rows) * stride;
        auto* pixel = reinterpret_cast<BYTE*>(bgra.data());
        for (int y = 0; y < quality.Height; ++y)
        {
            const auto* luma = nv12.data() + y * stride;
            const auto* chroma = uv + y / 2 * stride;
            for (int x = 0; x < quality.Width; ++x)
            {
                const int value = 298 * (luma[x] - 16) + 128;
                const int u = chroma[x & ~1] - 128, v = chroma[x | 1] - 128;
                *pixel++ = static_cast<BYTE>(std::clamp((value + 516 * u) >> 8, 0, 255));
                *pixel++ = static_cast<BYTE>(std::clamp((value - 100 * u - 208 * v) >> 8, 0, 255));
                *pixel++ = static_cast<BYTE>(std::clamp((value + 409 * v) >> 8, 0, 255));
                *pixel++ = 255;
            }
        }
    }
}
