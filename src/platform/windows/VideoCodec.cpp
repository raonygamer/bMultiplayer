#include <multiplayer/platform/windows/VideoCodec.hpp>

#include <multiplayer/platform/AVC.hpp>
#include <multiplayer/platform/windows/MediaTransform.hpp>

#include <wmcodecdsp.h>

#include <algorithm>
#include <chrono>
#include <cstring>

namespace multiplayer::platform::windows
{
    namespace
    {
        using winrt::check_hresult;
        using winrt::com_ptr;

        /// @param id System Media Foundation class.
        /// @return Local transform, null on systems without the codec.
        com_ptr<IMFTransform> Create(const CLSID& id) noexcept
        {
            com_ptr<IMFTransform> codec;
            CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(codec.put()));
            return codec;
        }

        /// Hardware codec activations returned in Media Foundation preference order.
        struct Encoders
        {
            /// @param media Platform lease.
            explicit Encoders(const Media& media)
            {
                const MFT_REGISTER_TYPE_INFO raw = { MFMediaType_Video, MFVideoFormat_NV12 };
                const MFT_REGISTER_TYPE_INFO compressed = { MFMediaType_Video, MFVideoFormat_H264 };
                media.Enumerate(MFT_CATEGORY_VIDEO_ENCODER, MFT_ENUM_FLAG_HARDWARE | MFT_ENUM_FLAG_SORTANDFILTER, &raw, &compressed, &Entries, &Count);
            }

            /// Release all activation references, including codecs not selected.
            ~Encoders()
            {
                for (UINT32 index = 0; index < Count; ++index)
                    Entries[index]->Release();
                CoTaskMemFree(Entries);
            }

            Encoders(const Encoders&) = delete;
            Encoders& operator=(const Encoders&) = delete;

            IMFActivate** Entries = nullptr; ///< Activation factories, never opened by the probe.
            UINT32 Count = 0;                ///< Number of available candidates.
        };

        /// A single activated hardware transform with explicit shutdown on rejection or fallback.
        struct Driver
        {
            /// @param entry Selected hardware codec factory.
            explicit Driver(IMFActivate* entry)
            {
                activation.copy_from(entry);
                check_hresult(activation->ActivateObject(IID_PPV_ARGS(Codec.put())));
            }

            /// Let the driver release its encoder session before selecting another one.
            ~Driver()
            {
                activation->ShutdownObject();
            }

            com_ptr<IMFTransform> Codec;     ///< Active encoder.
            com_ptr<IMFActivate> activation; ///< Factory responsible for shutdown.
        };

        /// System H.264 decoder, with a DXVA device when the driver accepts the selected format.
        class Decoder final : public VideoDecoder
        {
        public:
            /// @param format Independently checked wire dimensions.
            explicit Decoder(ShareQuality format) :
                quality(format),
                surface(format)
            {
                try
                {
                    OpenCodec(surface.GetDevice());
                }
                catch (const winrt::hresult_error&)
                {
                    OpenCodec(nullptr);
                }
            }

            bool Decode(std::span<const std::byte> annexB, std::vector<std::byte>& bgra) override
            {
                bgra.clear();
                if (annexB.empty() || annexB.size() > ScreenShare::Limit)
                    return false;
                const auto sample = media.Sample(static_cast<DWORD>(annexB.size()));
                {
                    Mapping mapped(sample.get(), true);
                    std::memcpy(mapped.Bytes.data(), annexB.data(), annexB.size());
                    mapped.Commit(static_cast<DWORD>(annexB.size()));
                }
                try
                {
                    Read(sample.get(), bgra);
                }
                catch (const winrt::hresult_error&)
                {
                    if (!accelerated)
                        return false;
                    // Some DXVA devices reject a profile only when the SPS reaches ProcessInput.
                    OpenCodec(nullptr);
                    if (!IsScreenFrame(annexB, true, quality))
                        return false;
                    Read(sample.get(), bgra);
                }
                return true;
            }

        private:
            /// @param device A device for DXVA, null to use the same decoder's CPU path.
            void OpenCodec(ID3D11Device* device)
            {
                codec.reset();
                auto selected = Create(CLSID_CMSH264DecoderMFT);
                if (!selected)
                    winrt::throw_hresult(MF_E_TOPO_CODEC_NOT_FOUND);
                codec = std::make_unique<MediaTransform>(media, quality, std::move(selected), false);
                codec->Start(device);
                accelerated = device != nullptr;
            }

            /// @param sample Compressed input retained by the MFT as needed.
            /// @param bgra Receives the latest output if the MFT produced one.
            void Read(IMFSample* sample, std::vector<std::byte>& bgra)
            {
                codec->Send(sample, false);
                for (unsigned i = 0; i < 8; ++i)
                {
                    const auto output = codec->Receive();
                    if (!output)
                        break;
                    const Texture texture(output.get());
                    if (texture.Surface)
                        surface.Decode(texture.Surface.get(), texture.Slice, bgra);
                    else
                    {
                        Mapping mapped(output.get());
                        surface.Decode(mapped.Bytes, codec->Stride, codec->Rows, bgra);
                    }
                }
            }

            Apartment thread;                      ///< The playback worker owns its COM apartment.
            Media media;                           ///< Codecs released before shutdown.
            ShareQuality quality;                  ///< Accepted format.
            VideoSurface surface;                  ///< Converts the decoded NV12 surface.
            std::unique_ptr<MediaTransform> codec; ///< One reference chain.
            bool accelerated = false;              ///< The current codec accepts a D3D manager.
        };
    }

    /// One hardware encoder session or the system CPU encoder after capability fallback.
    struct VideoCodec::Stream
    {
        using Clock = std::chrono::steady_clock; ///< Hardware stall deadline independent of title time.

        /// @param sink Consented source with active viewers.
        explicit Stream(ScreenSource& sink) :
            source(sink),
            quality(sink.GetQuality()),
            surface(quality)
        {
            if (!Hardware(surface.GetDevice()) && !Hardware(nullptr))
                Software();
        }

        /// Release the label together with the active session.
        ~Stream()
        {
            source.SetEncoder("");
        }

        /// @param device Device for shared texture input or null for staged NV12.
        /// @return Whether a hardware encoder accepted that input.
        bool Hardware(ID3D11Device* device)
        {
            const Encoders available(media);
            for (UINT32 index = 0; index < available.Count; ++index)
            {
                if (source.IsCancelled())
                    winrt::throw_hresult(HRESULT_FROM_WIN32(ERROR_CANCELLED));
                try
                {
                    driver = std::make_unique<Driver>(available.Entries[index]);
                    Start(driver->Codec, device);
                    source.SetEncoder("MEDIA FOUNDATION HW");
                    return true;
                }
                catch (const winrt::hresult_error&)
                {
                    codec.reset();
                    driver.reset();
                }
            }
            return false;
        }

        /// Keep GPU scaling even when encoding must run in software.
        void Software()
        {
            auto transform = Create(CLSID_CMSH264EncoderMFT);
            if (!transform)
                winrt::throw_hresult(MF_E_TOPO_CODEC_NOT_FOUND);
            Start(std::move(transform), nullptr);
            source.SetEncoder("SOFTWARE");
        }

        /// @param transform New MFT activated on this worker.
        /// @param device Optional device for zero-copy input.
        void Start(com_ptr<IMFTransform> transform, ID3D11Device* device)
        {
            codec = std::make_unique<MediaTransform>(media, quality, std::move(transform), true);
            codec->Start(device);
            direct = device != nullptr;
            bitstream = {};
            waiting = Clock::now();
            first = true;
        }

        /// Some drivers accept a texture manager but reject the first actual texture.
        /// Try staged hardware once before switching to the system software encoder.
        void Fallback()
        {
            codec.reset();
            driver.reset();
            if (direct && Hardware(nullptr))
                return;
            Software();
        }

        /// @param sample One encoder output in its negotiated NAL format.
        void Publish(IMFSample* sample)
        {
            Mapping mapped(sample);
            if (!codec->Header.empty())
            {
                if (!bitstream.Configure(codec->Header))
                    winrt::throw_hresult(MF_E_INVALID_STREAM_DATA);
                codec->Header.clear();
            }
            if (!bitstream.Publish(source, std::as_bytes(mapped.Bytes)))
                winrt::throw_hresult(MF_E_INVALID_STREAM_DATA);
            waiting = {};
        }

        /// Read completed output only. Driver timeouts trigger a bounded fallback on this worker.
        void Drain()
        {
            for (unsigned attempts = 0; attempts < 8; ++attempts)
            {
                const auto sample = codec->Receive();
                if (!sample)
                    break;
                Publish(sample.get());
            }
            if (driver && waiting != Clock::time_point{} && Clock::now() - waiting > std::chrono::seconds(2))
                winrt::throw_hresult(MF_E_NOTACCEPTING);
        }

        ScreenSource& source;                  ///< Owned by the granting interval.
        ShareQuality quality;                  ///< Fixed stream limits.
        Media media;                           ///< The active platform lease.
        VideoSurface surface;                  ///< Scaling and color conversion for this device.
        std::unique_ptr<Driver> driver;        ///< Optional hardware activation.
        std::unique_ptr<MediaTransform> codec; ///< Released before its activation.
        AVC bitstream;                         ///< Parameter sets and framing for this encoder.
        Clock::time_point waiting{};           ///< Oldest unfulfilled encoder request.
        bool direct = false;                   ///< The transform negotiated GPU texture input.
        bool first = true;                     ///< The stream needs its first IDR.
    };

    ScreenFeatures VideoCodec::Probe()
    {
        const Media media;
        const Encoders available(media);
        ScreenFeatures result;
        result.Capture = available.Count || Create(CLSID_CMSH264EncoderMFT);
        result.Decode = static_cast<bool>(Create(CLSID_CMSH264DecoderMFT));
        return result;
    }

    VideoCodec::VideoCodec(ScreenSource& sink) :
        stream(std::make_unique<Stream>(sink))
    {
    }

    VideoCodec::~VideoCodec() = default;

    ID3D11Device* VideoCodec::GetDevice() const noexcept
    {
        return stream->surface.GetDevice();
    }

    void VideoCodec::Pump()
    {
        try
        {
            stream->Drain();
        }
        catch (const winrt::hresult_error&)
        {
            if (!stream->driver)
                throw;
            stream->Fallback();
        }
    }

    bool VideoCodec::Submit(ID3D11Texture2D* frame, unsigned width, unsigned height, bool refresh)
    {
        try
        {
            if (!stream->codec->IsReady())
                return false;
            const auto sample = stream->codec->Allocate();
            if (!sample)
                return false;
            const Texture texture(sample.get());
            if (texture.Surface)
                stream->surface.Encode(frame, width, height, texture.Surface.get(), texture.Slice);
            else
            {
                Mapping mapped(sample.get(), true);
                stream->surface.Encode(frame, width, height, mapped.Bytes);
                mapped.Commit(stream->quality.Width * stream->quality.Height * 3 / 2);
            }
            stream->codec->Send(sample.get(), refresh || stream->first);
            stream->first = false;
            if (stream->waiting == Stream::Clock::time_point{})
                stream->waiting = Stream::Clock::now();
            stream->Drain();
            return true;
        }
        catch (const winrt::hresult_error&)
        {
            if (!stream->driver)
                throw;
            stream->Fallback();
            return false;
        }
    }
}

namespace multiplayer::platform
{
    std::unique_ptr<VideoDecoder> VideoDecoder::Open(ShareQuality quality)
    {
        if (!quality.IsValid())
            return {};
        return std::make_unique<windows::Decoder>(quality);
    }
}
