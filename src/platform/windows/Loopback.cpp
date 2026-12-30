#include <multiplayer/platform/windows/Loopback.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <audioclient.h>
#include <mmdeviceapi.h>
#include <winrt/base.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace multiplayer::platform::windows
{
    struct Loopback::Endpoint
    {
        /// @param sink Recipient of mono 48 kHz output samples.
        explicit Endpoint(ScreenSource& sink) :
            source(sink)
        {
            using winrt::check_hresult;
            winrt::com_ptr<IMMDeviceEnumerator> devices;
            check_hresult(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(devices.put())));
            winrt::com_ptr<IMMDevice> device;
            check_hresult(devices->GetDefaultAudioEndpoint(eRender, eConsole, device.put()));
            check_hresult(device->Activate(__uuidof(IAudioClient), CLSCTX_INPROC_SERVER, nullptr, client.put_void()));
            WAVEFORMATEX* raw = nullptr;
            check_hresult(client->GetMixFormat(&raw));
            const std::unique_ptr<WAVEFORMATEX, decltype(&CoTaskMemFree)> format(raw, CoTaskMemFree);
            bool floating = raw->wFormatTag == WAVE_FORMAT_IEEE_FLOAT;
            if (raw->wFormatTag == WAVE_FORMAT_EXTENSIBLE && raw->cbSize >= sizeof(WAVEFORMATEXTENSIBLE) - sizeof(WAVEFORMATEX))
            {
                const auto& subtype = reinterpret_cast<const WAVEFORMATEXTENSIBLE*>(raw)->SubFormat;
                floating = subtype == FloatSubtype;
            }
            // WASAPI supplies its native mix as interleaved float on shared endpoints.
            if (!floating || raw->wBitsPerSample != 32 || !raw->nChannels || raw->nChannels > 32 ||
                raw->nBlockAlign != raw->nChannels * sizeof(float) || raw->nSamplesPerSec < 8000 || raw->nSamplesPerSec > 384000)
                winrt::throw_hresult(AUDCLNT_E_UNSUPPORTED_FORMAT);
            channels = raw->nChannels;
            rate = raw->nSamplesPerSec;
            constexpr REFERENCE_TIME Queue = 2000000; // 200 ms of playback, drained every worker pass.
            check_hresult(client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, Queue, 0, raw, nullptr));
            check_hresult(client->GetService(IID_PPV_ARGS(capture.put())));
            check_hresult(client->Start());
        }

        /// Stop reading the default endpoint. A change of device requires another opt-in.
        ~Endpoint()
        {
            client->Stop();
        }

        /// @param input Interleaved floating-point playback, null for a silent packet.
        /// @param frames Number of complete frames available.
        void Convert(const float* input, UINT32 frames) noexcept
        {
            constexpr unsigned OutputRate = 48000;
            unsigned size = 0;
            for (UINT32 i = 0; i < frames; ++i)
            {
                float current = 0.f;
                if (input)
                {
                    for (unsigned ch = 0; ch < channels; ++ch)
                        current += input[ch];
                    input += channels;
                    current = std::isfinite(current) ? std::clamp(current / channels, -1.f, 1.f) : 0.f;
                }
                if (!started)
                {
                    previous = current;
                    started = true;
                }
                while (phase < OutputRate)
                {
                    block[size++] = std::lerp(previous, current, static_cast<float>(phase) / OutputRate);
                    if (size == block.size())
                    {
                        source.Audio(block);
                        size = 0;
                    }
                    phase += rate;
                }
                phase -= OutputRate;
                previous = current;
            }
            if (size)
                source.Audio(std::span(block).first(size));
        }

        /// @return Whether the selected endpoint remains usable.
        bool Drain() noexcept
        {
            for (unsigned packets = 0; packets < 24 && !source.IsCancelled(); ++packets)
            {
                BYTE* data = nullptr;
                UINT32 count = 0;
                DWORD flags = 0;
                const auto status = capture->GetBuffer(&data, &count, &flags, nullptr, nullptr);
                if (status == AUDCLNT_S_BUFFER_EMPTY)
                    break;
                if (FAILED(status))
                    return false;
                if (flags & AUDCLNT_BUFFERFLAGS_DATA_DISCONTINUITY)
                {
                    phase = 0;
                    started = false;
                }
                Convert(flags & AUDCLNT_BUFFERFLAGS_SILENT ? nullptr : reinterpret_cast<const float*>(data), count);
                if (FAILED(capture->ReleaseBuffer(count)))
                    return false;
            }
            return true;
        }

        /// IEEE float subtype of WAVEFORMATEXTENSIBLE, identical to the standard four-byte sample format.
        static constexpr GUID FloatSubtype = { WAVE_FORMAT_IEEE_FLOAT, 0, 0x0010, { 0x80, 0, 0, 0xAA, 0, 0x38, 0x9B, 0x71 } };
        ScreenSource& source;                        ///< Worker-owned destination.
        winrt::com_ptr<IAudioClient> client;         ///< Shared-mode playback endpoint.
        winrt::com_ptr<IAudioCaptureClient> capture; ///< Loopback stream, never a microphone.
        std::array<float, 960> block;                ///< Reusable 20 ms downmix scratch.
        unsigned channels = 0;                       ///< Interleaved endpoint channels.
        unsigned rate = 0;                           ///< Render endpoint sample rate.
        unsigned phase = 0;                          ///< Integer phase avoids clock drift between packets.
        float previous = 0.f;                        ///< Previous downmixed sample across packet boundaries.
        bool started = false;                        ///< Interpolation has a valid left edge.
    };

    Loopback::Loopback(ScreenSource& sink)
    {
        if (sink.WantsAudio())
        {
            try
            {
                endpoint = std::make_unique<Endpoint>(sink);
            }
            catch (const winrt::hresult_error&)
            {
                sink.Audio({});
            }
        }
    }

    Loopback::~Loopback() = default;

    void Loopback::Pump() noexcept
    {
        if (endpoint && !endpoint->Drain())
        {
            endpoint->source.Audio({});
            endpoint.reset();
        }
    }
}
