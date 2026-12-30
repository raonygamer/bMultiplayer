#include <multiplayer/platform/windows/Loopback.hpp>
#include <multiplayer/platform/windows/VideoCodec.hpp>

#include <shobjidl_core.h>
#include <windows.graphics.directx.direct3d11.interop.h>
#include <winrt/windows.foundation.h>
#include <winrt/windows.graphics.capture.h>
#include <winrt/windows.graphics.directx.direct3d11.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <optional>

namespace multiplayer::platform
{
    namespace
    {
        using namespace winrt::Windows::Graphics::Capture;
        using namespace std::chrono_literals;
        using winrt::Windows::Foundation::AsyncStatus;
        using winrt::Windows::Graphics::DirectX::DirectXPixelFormat;
        using winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice;

        /// The picker is bound to the foreground window of this process and runs on its own STA.
        /// @param delay Maximum idle milliseconds between cancellation and data checks.
        /// @return False on thread shutdown.
        bool PumpMessages(DWORD delay = 8) noexcept
        {
            MsgWaitForMultipleObjectsEx(0, nullptr, delay, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
            MSG message;
            for (unsigned i = 0; i < 64 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i)
            {
                if (message.message == WM_QUIT)
                    return false;
                TranslateMessage(&message);
                DispatchMessageW(&message);
            }
            return true;
        }

        /// @param source Request that owns this picker.
        /// @return The chosen window or monitor, null on dismissal or cancellation.
        GraphicsCaptureItem Choose(ScreenSource& source)
        {
            DWORD process = 0;
            const auto owner = GetForegroundWindow();
            if (!owner || !GetWindowThreadProcessId(owner, &process) || process != GetCurrentProcessId())
                winrt::throw_hresult(E_ACCESSDENIED);
            GraphicsCapturePicker picker;
            winrt::check_hresult(picker.as<IInitializeWithWindow>()->Initialize(owner));
            if (source.IsCancelled())
                return nullptr;
            const auto selection = picker.PickSingleItemAsync();
            while (selection.Status() == AsyncStatus::Started)
            {
                if (source.IsCancelled() || !PumpMessages())
                {
                    selection.Cancel();
                    return nullptr;
                }
            }
            if (selection.Status() == AsyncStatus::Canceled || source.IsCancelled())
                return nullptr;
            return selection.GetResults();
        }

        /// @param codec Device shared between the capture frame pool and video processor.
        /// @return The same DXGI device as a WinRT interface.
        IDirect3DDevice CaptureDevice(const windows::VideoCodec& codec)
        {
            winrt::com_ptr<IDXGIDevice> graphics;
            winrt::check_hresult(codec.GetDevice()->QueryInterface(IID_PPV_ARGS(graphics.put())));
            winrt::com_ptr<IInspectable> object;
            winrt::check_hresult(CreateDirect3D11DeviceFromDXGIDevice(graphics.get(), object.put()));
            return object.as<IDirect3DDevice>();
        }

        /// One grant and a fixed-size free-threaded capture queue. No unselected source is ever opened.
        struct Capture
        {
            /// BGRA desktop frames supplied by Windows Graphics Capture.
            static constexpr auto Format = DirectXPixelFormat::B8G8R8A8UIntNormalized;
            static constexpr int Buffers = 3; ///< One held for IDR requests and two owned by the pool.

            /// @param device Encoder's D3D11 device.
            /// @param item Explicit system selection.
            Capture(const IDirect3DDevice& device, const GraphicsCaptureItem& item) :
                size(item.Size()),
                pool(Direct3D11CaptureFramePool::CreateFreeThreaded(device, Format, Buffers, size)),
                session(pool.CreateCaptureSession(item))
            {
            }

            /// Release the latest frame, close the grant and end OS capture on every exit.
            ~Capture()
            {
                const auto close = [](const auto& object)
                {
                    try
                    {
                        if (object)
                            object.Close();
                    }
                    catch (const winrt::hresult_error&)
                    {
                        // Windows may already have revoked the selection.
                    }
                };
                close(latest);
                close(session);
                close(pool);
            }

            /// @param device Original capture device.
            /// @return Whether a new correctly sized image is ready.
            bool Read(const IDirect3DDevice& device)
            {
                bool changed = false;
                for (int i = 0; i < Buffers; ++i)
                {
                    auto next = pool.TryGetNextFrame();
                    if (!next)
                        break;
                    if (latest)
                    {
                        latest.Close();
                        latest = nullptr;
                    }
                    const auto extent = next.ContentSize();
                    if (extent.Width != size.Width || extent.Height != size.Height)
                    {
                        next.Close();
                        if (extent.Width > 0 && extent.Height > 0)
                        {
                            pool.Recreate(device, Format, Buffers, extent);
                            size = extent;
                        }
                        return false;
                    }
                    latest = std::move(next);
                    changed = true;
                }
                return changed;
            }

            /// @return The held frame's native texture without staging or mapping it.
            winrt::com_ptr<ID3D11Texture2D> GetTexture() const
            {
                const auto access = latest.Surface().as<::Windows::Graphics::DirectX::Direct3D11::IDirect3DDxgiInterfaceAccess>();
                winrt::com_ptr<ID3D11Texture2D> texture;
                winrt::check_hresult(access->GetInterface(IID_PPV_ARGS(texture.put())));
                return texture;
            }

            winrt::Windows::Graphics::SizeInt32 size; ///< Extent for the current allocation.
            Direct3D11CaptureFramePool pool;          ///< Receives frames on the platform worker.
            GraphicsCaptureSession session;           ///< Visible OS capture indicator.
            Direct3D11CaptureFrame latest{ nullptr }; ///< Retained until replacement or revocation.
        };

        /// Ask Windows to avoid producing unused frames on recent SDKs and OS builds.
        /// @param session Capture session returned by the picker.
        /// @param interval Shortest useful period for this viewer.
        void SetInterval(const auto& session, std::chrono::microseconds interval)
        {
            if constexpr (requires { session.MinUpdateInterval(interval); })
            {
                try
                {
                    session.MinUpdateInterval(interval);
                }
                catch (const winrt::hresult_error&)
                {
                    // The OS may lack this optional interface or reject a faster interval.
                    // Pump still limits the encoder and the queue stays bounded.
                }
            }
        }

        /// A viewing interval with its own capture, codec and fresh reference chain.
        class Stream final
        {
        public:
            /// @param source Current consent and peer subscriptions.
            /// @param item Selected surface, retained independently between intervals.
            Stream(ScreenSource& source, const GraphicsCaptureItem& item) :
                codec(source),
                device(CaptureDevice(codec)),
                capture(device, item),
                interval(1000000us / source.GetQuality().Rate)
            {
                SetInterval(capture.session, interval);
            }

            /// Begin OS capture once a still-current subscriber has been confirmed.
            void Start()
            {
                capture.session.StartCapture();
            }

            /// @param source Active share. Reuse the last image for refresh requests on static windows.
            void Pump(ScreenSource& source)
            {
                codec.Pump();
                const auto now = Clock::now();
                if (now < next)
                    return;
                next = std::max(next + interval, now + interval / 2);
                const bool changed = capture.Read(device);
                if (!capture.latest)
                    return;
                const bool key = source.TakeKeyframe() || now >= refresh;
                if (key || changed)
                {
                    const auto texture = capture.GetTexture();
                    if (!codec.Submit(texture.get(), capture.size.Width, capture.size.Height, key))
                        refresh = now;
                    else if (key)
                        refresh = now + 2s;
                }
            }

        private:
            using Clock = std::chrono::steady_clock; ///< Independent of wall time and the title clock.
            windows::VideoCodec codec;               ///< Active only for a subscribed viewer.
            IDirect3DDevice device;                  ///< Same native device as the encoder.
            Capture capture;                         ///< OS capture session and latest consented frame.
            std::chrono::microseconds interval;      ///< Period of the requested frame rate.
            Clock::time_point next = Clock::now();   ///< Earliest next frame.
            Clock::time_point refresh = next;        ///< Deadline for the next IDR.
        };
    }

    ScreenFeatures ScreenSource::Probe()
    {
        windows::Apartment thread;
        auto features = windows::VideoCodec::Probe();
        try
        {
            features.Capture = features.Capture && GraphicsCaptureSession::IsSupported() && winrt::try_get_activation_factory<Direct3D11CaptureFramePool, IDirect3D11CaptureFramePoolStatics2>();
        }
        catch (const winrt::hresult_error&)
        {
            features.Capture = false;
        }
        features.Audio = features.Capture ? ShareAudio::System : ShareAudio::Unavailable;
        return features;
    }

    ShareState ScreenSource::Run()
    {
        windows::Apartment thread(winrt::apartment_type::single_threaded);
        try
        {
            const auto item = Choose(*this);
            if (!item || IsCancelled())
                return ShareState::Idle;
            const auto closed = std::make_shared<std::atomic<bool>>(false);
            const auto revoker = item.Closed(winrt::auto_revoke, [closed](const auto&, const auto&)
            {
                closed->store(true);
            });
            SetLive();
            std::optional<Stream> stream;
            std::optional<windows::Loopback> playbackDevice;
            while (!IsCancelled() && !closed->load() && PumpMessages(stream || playbackDevice ? 8 : 40))
            {
                if (IsCancelled() || closed->load())
                    break;
                if (!HasAudience())
                    stream.reset();
                else if (!stream)
                {
                    stream.emplace(*this, item);
                    if (HasAudience() && !closed->load())
                        stream->Start();
                    else
                        stream.reset();
                }
                else
                    stream->Pump(*this);
                if (!WantsAudio() || !HasAudioAudience())
                    playbackDevice.reset();
                else if (!playbackDevice)
                    playbackDevice.emplace(*this);
                else
                    playbackDevice->Pump();
            }
            return ShareState::Idle;
        }
        catch (const winrt::hresult_error& error)
        {
            return IsCancelled() || error.code() == RO_E_CLOSED || error.code() == HRESULT_FROM_WIN32(ERROR_CANCELLED) ? ShareState::Idle : ShareState::Failed;
        }
    }
}
