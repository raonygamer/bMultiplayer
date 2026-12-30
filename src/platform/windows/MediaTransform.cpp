#include <multiplayer/platform/windows/MediaTransform.hpp>

#include <codecapi.h>
#include <wmcodecdsp.h>

#include <algorithm>

namespace multiplayer::platform::windows
{
    namespace
    {
        using winrt::check_hresult;

        /// @param high Most significant DWORD.
        /// @param low Least significant DWORD.
        /// @return A size or ratio in Media Foundation attribute representation.
        constexpr UINT64 Pair(UINT32 high, UINT32 low)
        {
            return (static_cast<UINT64>(high) << 32) | low;
        }

        /// @param quality Negotiated rate and size.
        /// @return Minimum AVC level accommodating both macroblock count and rate.
        unsigned Level(ShareQuality quality)
        {
            if (quality.Height == 360)
                return quality.Rate > 30 ? 31 : 30;
            if (quality.Height == 720)
                return quality.Rate > 30 ? 32 : 31;
            if (quality.Height == 1080)
                return quality.Rate > 30 ? 42 : 40;
            return quality.Rate > 30 ? 51 : 50;
        }

        /// Apply a best-effort setting to a transform. The encoded stream is always verified independently.
        /// @param codec Optional codec controls.
        /// @param key Media Foundation parameter.
        /// @param value Unsigned codec control.
        void Configure(ICodecAPI* codec, const GUID& key, UINT32 value)
        {
            if (!codec)
                return;
            VARIANT parameter{};
            parameter.vt = VT_UI4;
            parameter.ulVal = value;
            codec->SetValue(&key, &parameter);
        }
    }

    Media::Media()
    {
        check_hresult(Function<decltype(&MFStartup)>("MFStartup")(MF_VERSION, MFSTARTUP_LITE));
    }

    Media::~Media()
    {
        shutdown();
    }

    winrt::com_ptr<IMFMediaType> Media::Type(ShareQuality quality, bool compressed) const
    {
        winrt::com_ptr<IMFMediaType> result;
        check_hresult(type(result.put()));
        check_hresult(result->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        check_hresult(result->SetGUID(MF_MT_SUBTYPE, compressed ? MFVideoFormat_H264 : MFVideoFormat_NV12));
        check_hresult(result->SetUINT64(MF_MT_FRAME_SIZE, Pair(quality.Width, quality.Height)));
        check_hresult(result->SetUINT64(MF_MT_FRAME_RATE, Pair(quality.Rate, 1)));
        check_hresult(result->SetUINT64(MF_MT_PIXEL_ASPECT_RATIO, Pair(1, 1)));
        check_hresult(result->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive));
        check_hresult(result->SetUINT32(MF_MT_YUV_MATRIX, MFVideoTransferMatrix_BT601));
        check_hresult(result->SetUINT32(MF_MT_VIDEO_NOMINAL_RANGE, MFNominalRange_16_235));
        if (compressed)
        {
            check_hresult(result->SetUINT32(MF_MT_AVG_BITRATE, quality.GetBitrate()));
            check_hresult(result->SetUINT32(MF_MT_MPEG2_PROFILE, eAVEncH264VProfile_Base));
            check_hresult(result->SetUINT32(MF_MT_MPEG2_LEVEL, Level(quality)));
        }
        else
        {
            check_hresult(result->SetUINT32(MF_MT_DEFAULT_STRIDE, quality.Width));
            check_hresult(result->SetUINT32(MF_MT_SAMPLE_SIZE, quality.Width * quality.Height * 3 / 2));
            check_hresult(result->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE));
        }
        return result;
    }

    winrt::com_ptr<IMFSample> Media::Sample(DWORD capacity, DWORD alignment) const
    {
        winrt::com_ptr<IMFSample> result;
        winrt::com_ptr<IMFMediaBuffer> storage;
        check_hresult(sample(result.put()));
        check_hresult(buffer(capacity, alignment, storage.put()));
        check_hresult(result->AddBuffer(storage.get()));
        return result;
    }

    Mapping::Mapping(IMFSample* sample, bool write)
    {
        check_hresult(sample->ConvertToContiguousBuffer(buffer.put()));
        BYTE* bytes = nullptr;
        DWORD capacity = 0, length = 0;
        check_hresult(buffer->Lock(&bytes, &capacity, &length));
        Bytes = { bytes, write ? capacity : length };
    }

    Mapping::~Mapping()
    {
        buffer->Unlock();
    }

    void Mapping::Commit(DWORD length)
    {
        check_hresult(buffer->SetCurrentLength(length));
    }

    Texture::Texture(IMFSample* sample)
    {
        winrt::com_ptr<IMFMediaBuffer> buffer;
        check_hresult(sample->GetBufferByIndex(0, buffer.put()));
        if (const auto dxgi = buffer.try_as<IMFDXGIBuffer>())
        {
            check_hresult(dxgi->GetResource(IID_PPV_ARGS(Surface.put())));
            check_hresult(dxgi->GetSubresourceIndex(&Slice));
        }
    }

    MediaTransform::MediaTransform(const Media& service, ShareQuality settings, winrt::com_ptr<IMFTransform> codec, bool encode) :
        media(service),
        quality(settings),
        transform(std::move(codec)),
        encoding(encode)
    {
    }

    MediaTransform::~MediaTransform()
    {
        transform->ProcessMessage(MFT_MESSAGE_COMMAND_FLUSH, 0);
        transform->ProcessMessage(MFT_MESSAGE_NOTIFY_END_STREAMING, 0);
        if (manager)
            transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, 0);
    }

    void MediaTransform::Start(ID3D11Device* gpu)
    {
        winrt::com_ptr<IMFAttributes> attributes;
        check_hresult(transform->GetAttributes(attributes.put()));
        UINT32 async = 0;
        if (SUCCEEDED(attributes->GetUINT32(MF_TRANSFORM_ASYNC, &async)) && async)
        {
            check_hresult(attributes->SetUINT32(MF_TRANSFORM_ASYNC_UNLOCK, TRUE));
            events = transform.as<IMFMediaEventGenerator>();
        }
        attributes->SetUINT32(MF_LOW_LATENCY, TRUE);
        if (gpu)
        {
            UINT32 aware = 0;
            check_hresult(attributes->GetUINT32(MF_SA_D3D11_AWARE, &aware));
            if (!aware)
                winrt::throw_hresult(E_NOINTERFACE);
            UINT token = 0;
            check_hresult(media.Manager(&token, manager.put()));
            check_hresult(manager->ResetDevice(gpu, token));
            check_hresult(transform->ProcessMessage(MFT_MESSAGE_SET_D3D_MANAGER, reinterpret_cast<ULONG_PTR>(manager.get())));
        }

        const auto compressed = media.Type(quality, true);
        if (encoding)
        {
            const auto options = transform.try_as<ICodecAPI>();
            Configure(options.get(), CODECAPI_AVEncCommonRateControlMode, eAVEncCommonRateControlMode_CBR);
            Configure(options.get(), CODECAPI_AVEncCommonMeanBitRate, quality.GetBitrate());
            Configure(options.get(), CODECAPI_AVEncMPVDefaultBPictureCount, 0);
            Configure(options.get(), CODECAPI_AVEncMPVGOPSize, 2 * quality.Rate);
            check_hresult(transform->SetOutputType(0, compressed.get(), 0));
            const auto raw = media.Type(quality, false);
            check_hresult(transform->SetInputType(0, raw.get(), 0));
            if (SUCCEEDED(media.Allocator(IID_PPV_ARGS(pool.put()))))
            {
                winrt::com_ptr<IMFAttributes> settings;
                check_hresult(media.Attributes(settings.put(), 1));
                if (manager)
                {
                    check_hresult(pool->SetDirectXManager(manager.get()));
                    check_hresult(settings->SetUINT32(MF_SA_D3D11_BINDFLAGS, D3D11_BIND_RENDER_TARGET));
                }
                if (FAILED(pool->InitializeSampleAllocatorEx(2, 8, settings.get(), raw.get())))
                    pool = nullptr;
            }
            if (manager && !pool)
                winrt::throw_hresult(E_NOINTERFACE);
        }
        else
            check_hresult(transform->SetInputType(0, compressed.get(), 0));
        Output();
        check_hresult(transform->ProcessMessage(MFT_MESSAGE_NOTIFY_BEGIN_STREAMING, 0));
        check_hresult(transform->ProcessMessage(MFT_MESSAGE_NOTIFY_START_OF_STREAM, 0));
    }

    void MediaTransform::Output()
    {
        if (!encoding)
        {
            winrt::com_ptr<IMFMediaType> raw;
            for (DWORD index = 0;; ++index)
            {
                raw = nullptr;
                check_hresult(transform->GetOutputAvailableType(0, index, raw.put()));
                GUID type;
                check_hresult(raw->GetGUID(MF_MT_SUBTYPE, &type));
                if (type == MFVideoFormat_NV12)
                    break;
            }
            UINT64 size = 0;
            check_hresult(raw->GetUINT64(MF_MT_FRAME_SIZE, &size));
            const auto width = static_cast<UINT32>(size >> 32);
            Rows = static_cast<UINT32>(size);
            if (width != static_cast<unsigned>(quality.Width) || Rows < static_cast<unsigned>(quality.Height) || Rows > static_cast<unsigned>((quality.Height + 15) & ~15))
                winrt::throw_hresult(MF_E_INVALIDMEDIATYPE);
            if (FAILED(raw->GetUINT32(MF_MT_DEFAULT_STRIDE, &Stride)))
                Stride = width;
            if (Stride < width || Stride > 4 * width)
                winrt::throw_hresult(MF_E_INVALIDMEDIATYPE);
            check_hresult(transform->SetOutputType(0, raw.get(), 0));
        }
        else
        {
            winrt::com_ptr<IMFMediaType> compressed;
            check_hresult(transform->GetOutputCurrentType(0, compressed.put()));
            UINT32 size = 0;
            if (SUCCEEDED(compressed->GetBlobSize(MF_MT_MPEG_SEQUENCE_HEADER, &size)) && size && size <= 4096)
            {
                Header.resize(size);
                check_hresult(compressed->GetBlob(MF_MT_MPEG_SEQUENCE_HEADER, reinterpret_cast<BYTE*>(Header.data()), size, nullptr));
            }
        }
        scratch = nullptr;
        MFT_OUTPUT_STREAM_INFO info{};
        check_hresult(transform->GetOutputStreamInfo(0, &info));
        if (!(info.dwFlags & (MFT_OUTPUT_STREAM_PROVIDES_SAMPLES | MFT_OUTPUT_STREAM_CAN_PROVIDE_SAMPLES)))
        {
            const DWORD minimum = encoding ? static_cast<DWORD>(ScreenShare::Limit) : Stride * Rows * 3 / 2;
            scratch = media.Sample(std::max(minimum, info.cbSize), info.cbAlignment);
        }
    }

    winrt::com_ptr<IMFSample> MediaTransform::Allocate()
    {
        if (!pool)
            return media.Sample(quality.Width * quality.Height * 3 / 2);
        winrt::com_ptr<IMFSample> frame;
        const auto status = pool->AllocateSample(frame.put());
        if (status != MF_E_SAMPLEALLOCATOR_EMPTY)
            check_hresult(status);
        return frame;
    }

    bool MediaTransform::IsReady() const noexcept
    {
        return !events || capacity;
    }

    void MediaTransform::Send(IMFSample* sample, bool key)
    {
        const LONGLONG duration = 10000000 / quality.Rate;
        if (key)
            Configure(transform.try_as<ICodecAPI>().get(), CODECAPI_AVEncVideoForceKeyFrame, 1);
        check_hresult(sample->SetSampleTime(clock));
        check_hresult(sample->SetSampleDuration(duration));
        check_hresult(transform->ProcessInput(0, sample, 0));
        if (events)
            --capacity;
        clock += duration;
    }

    bool MediaTransform::Available()
    {
        if (!events)
            return true;
        for (unsigned i = 0; i < 32; ++i)
        {
            winrt::com_ptr<IMFMediaEvent> event;
            const auto result = events->GetEvent(MF_EVENT_FLAG_NO_WAIT, event.put());
            if (result == MF_E_NO_EVENTS_AVAILABLE)
                return false;
            check_hresult(result);
            MediaEventType type;
            HRESULT status = S_OK;
            check_hresult(event->GetType(&type));
            check_hresult(event->GetStatus(&status));
            check_hresult(status);
            if (type == METransformHaveOutput)
                return true;
            if (type == METransformNeedInput)
                ++capacity;
        }
        return false;
    }

    winrt::com_ptr<IMFSample> MediaTransform::Receive()
    {
        if (!Available())
            return nullptr;
        for (unsigned attempt = 0; attempt < 2; ++attempt)
        {
            MFT_OUTPUT_DATA_BUFFER output{};
            if (scratch)
            {
                winrt::com_ptr<IMFMediaBuffer> buffer;
                check_hresult(scratch->GetBufferByIndex(0, buffer.put()));
                check_hresult(buffer->SetCurrentLength(0));
                output.pSample = scratch.get();
            }
            DWORD status = 0;
            const auto result = transform->ProcessOutput(0, 1, &output, &status);
            if (output.pEvents)
                output.pEvents->Release();
            winrt::com_ptr<IMFSample> frame;
            if (output.pSample != scratch.get())
                frame.attach(output.pSample);
            else
                frame = scratch;
            if (result == MF_E_TRANSFORM_NEED_MORE_INPUT)
                return nullptr;
            if (result == MF_E_TRANSFORM_STREAM_CHANGE)
            {
                Output();
                continue;
            }
            check_hresult(result);
            return frame;
        }
        winrt::throw_hresult(MF_E_INVALIDMEDIATYPE);
    }
}
