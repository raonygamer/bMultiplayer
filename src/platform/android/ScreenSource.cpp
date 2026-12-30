#include <multiplayer/platform/android/VideoCodec.hpp>

#include <foundry/host/platform/android/Environment.hpp>

#include <android/native_window_jni.h>
#include <jni.h>

#include <array>
#include <chrono>
#include <thread>

namespace foundry::host::platform::android
{
    /// Runtime builds predating the activity bridge can still decode video.
    void* GetJNIActivity() noexcept __attribute__((weak));
}

namespace multiplayer::platform
{
    namespace
    {
        /// Worker-local JNI references for one user-selected projection.
        class Projection final
        {
        public:
            /// Check whether the installed activity supports projection. Never ask for consent during the probe.
            Projection()
            {
                using namespace foundry::host::platform::android;
                if (!GetJNIActivity)
                    return;
                auto* local = static_cast<JNIEnv*>(GetJNIEnvironment());
                if (!local)
                    return;
                if (local->PushLocalFrame(16) < 0)
                {
                    local->ExceptionClear();
                    return;
                }
                vm = local;
                activity = static_cast<jobject>(GetJNIActivity());
                const auto type = activity ? vm->GetObjectClass(activity) : nullptr;
                open = type ? vm->GetMethodID(type, "requestProjection", "(Z)Ljava/lang/Object;") : nullptr;
                Clear();
            }

            /// Release the grant even if a partial initialization failed.
            ~Projection()
            {
                if (!vm)
                    return;
                if (request && close)
                    vm->CallVoidMethod(request, close);
                Clear();
                vm->PopLocalFrame(nullptr);
            }

            /// @return Whether the activity supports consent-based projection.
            bool IsAvailable() const noexcept
            {
                return open != nullptr;
            }

            /// @param audio Whether the user opted into permitted playback.
            /// @return True while the request is waiting for the picker or active.
            bool Start(bool audio)
            {
                if (!open)
                    return false;
                request = vm->CallObjectMethod(activity, open, static_cast<jboolean>(audio));
                if (Clear() || !request)
                    return false;
                const auto type = vm->GetObjectClass(request);
                if (Clear() || !type)
                    return false;
                close = vm->GetMethodID(type, "close", "()V");
                status = close ? vm->GetMethodID(type, "getState", "()I") : nullptr;
                attach = status ? vm->GetMethodID(type, "setSurface", "(Landroid/view/Surface;II)Z") : nullptr;
                playback = attach ? vm->GetMethodID(type, "setPlayback", "(Z)Z") : nullptr;
                read = playback ? vm->GetMethodID(type, "readPlayback", "(Ljava/nio/ByteBuffer;)I") : nullptr;
                if (Clear() || !read)
                    return false;
                samples = vm->NewDirectByteBuffer(stereo.data(), sizeof(stereo));
                return !Clear() && samples;
            }

            /// @return The request state from the current projection service.
            int GetState()
            {
                const auto result = vm->CallIntMethod(request, status);
                return Clear() ? 4 : result;
            }

            /// @param target Encoder input surface. Null suspends video without a second picker.
            /// @param quality Negotiated dimensions.
            /// @return Whether the existing virtual display accepted this input.
            bool SetSurface(ANativeWindow* target, ShareQuality quality)
            {
                const auto surface = target ? ANativeWindow_toSurface(vm, target) : nullptr;
                if (Clear() || (target && !surface))
                    return false;
                const auto active = vm->CallBooleanMethod(request, attach, surface, quality.Width, quality.Height);
                if (surface)
                    vm->DeleteLocalRef(surface);
                return !Clear() && active;
            }

            /// @param output Bounded queue for the currently authorized audio listeners.
            void Playback(ScreenSource& output)
            {
                const bool wanted = output.HasAudioAudience();
                if (wanted != listening)
                {
                    listening = wanted;
                    const auto enabled = vm->CallBooleanMethod(request, playback, static_cast<jboolean>(wanted));
                    recording = !Clear() && enabled && wanted;
                }
                if (!recording)
                    return;
                for (int block = 0; block < 4; ++block)
                {
                    const auto bytes = vm->CallIntMethod(request, read, samples);
                    if (Clear() || bytes < 0 || bytes > static_cast<int>(sizeof(stereo)))
                    {
                        vm->CallBooleanMethod(request, playback, JNI_FALSE);
                        Clear();
                        recording = false;
                        output.Audio({});
                        break;
                    }
                    const auto count = static_cast<std::size_t>(bytes) / 4;
                    if (!count)
                        break;
                    for (std::size_t i = 0; i < count; ++i)
                        mono[i] = (stereo[2 * i] + stereo[2 * i + 1]) / 65536.f;
                    output.Audio(std::span<const float>(mono).first(count));
                }
            }

        private:
            /// @return True when an optional Android facility failed.
            bool Clear() const
            {
                if (!vm->ExceptionCheck())
                    return false;
                vm->ExceptionClear();
                return true;
            }

            JNIEnv* vm = nullptr;                       ///< Borrowed on this worker only.
            jobject activity = nullptr;                 ///< Currently resumed activity.
            jobject request = nullptr;                  ///< One nonpersistent projection request.
            jobject samples = nullptr;                  ///< View of the reusable native stereo buffer.
            jmethodID open = nullptr;                   ///< Android permission picker.
            jmethodID close = nullptr;                  ///< Stop projection and release foreground service.
            jmethodID status = nullptr;                 ///< Picker result or revocation.
            jmethodID attach = nullptr;                 ///< Virtual display surface switch.
            jmethodID playback = nullptr;               ///< Start or release the authorized AudioRecord.
            jmethodID read = nullptr;                   ///< Nonblocking stereo playback read.
            std::array<std::int16_t, 1920> stereo = {}; ///< Direct interleaved PCM storage.
            std::array<float, 960> mono = {};           ///< Downmix scratch for Opus.
            bool listening = false;                     ///< Current request state.
            bool recording = false;                     ///< Service accepted this particular playback request.
        };
    }

    ScreenFeatures ScreenSource::Probe()
    {
        auto features = android::VideoEncoder::Probe();
        features.Capture = features.Capture && Projection().IsAvailable();
        if (features.Capture)
            features.Audio = ShareAudio::Playback;
        return features;
    }

    ShareState ScreenSource::Run()
    {
        std::unique_ptr<android::VideoEncoder> encoder;
        Projection projection;
        if (!projection.Start(WantsAudio()))
            return ShareState::Failed;
        std::size_t candidate = 0;
        bool authorized = false;
        while (!IsCancelled())
        {
            const auto state = projection.GetState();
            if (!state)
            {
                std::this_thread::sleep_for(std::chrono::milliseconds(25));
                continue;
            }
            if (state > 2)
                return state == 3 ? ShareState::Idle : ShareState::Failed;
            if (!authorized)
            {
                SetLive(state == 2);
                authorized = true;
            }
            projection.Playback(*this);
            if (HasAudience())
            {
                if (!encoder)
                {
                    encoder = android::VideoEncoder::Open(GetQuality(), candidate);
                    if (!encoder || !projection.SetSurface(encoder->GetSurface(), GetQuality()))
                        return ShareState::Failed;
                    SetEncoder(encoder->GetName());
                }
                if (!encoder->Poll(*this))
                {
                    projection.SetSurface(nullptr, GetQuality());
                    encoder.reset();
                }
            }
            else
            {
                if (encoder)
                {
                    if (!projection.SetSurface(nullptr, GetQuality()))
                        return ShareState::Failed;
                    encoder.reset();
                    candidate = 0;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(WantsAudio() ? 10 : 40));
            }
        }
        return ShareState::Idle;
    }
}
