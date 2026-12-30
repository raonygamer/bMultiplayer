#include <multiplayer/platform/android/Codec.hpp>

#include <foundry/host/platform/android/Environment.hpp>

#include <jni.h>

#include <algorithm>
#include <cstring>

namespace multiplayer::platform::android
{
    namespace
    {
        /// Android's public MediaCodecList remains available on API levels predating native codec discovery.
        class Discovery final
        {
        public:
            /// @return System-preferred AVC codecs. Exceptions during discovery disable the optional service.
            std::vector<Codec> Enumerate()
            {
                if (!vm || vm->PushLocalFrame(16) < 0)
                    return {};
                pushed = true;
                const auto list = vm->FindClass("android/media/MediaCodecList");
                const auto type = list ? vm->FindClass("android/media/MediaCodecInfo") : nullptr;
                const auto constructor = type ? vm->GetMethodID(list, "<init>", "(I)V") : nullptr;
                const auto enumerate = constructor ? vm->GetMethodID(list, "getCodecInfos", "()[Landroid/media/MediaCodecInfo;") : nullptr;
                name = enumerate ? vm->GetMethodID(type, "getName", "()Ljava/lang/String;") : nullptr;
                encoder = name ? vm->GetMethodID(type, "isEncoder", "()Z") : nullptr;
                accelerated = encoder ? vm->GetMethodID(type, "isHardwareAccelerated", "()Z") : nullptr;
                types = accelerated ? vm->GetMethodID(type, "getSupportedTypes", "()[Ljava/lang/String;") : nullptr;
                if (!types)
                    return {};
                const auto service = vm->NewObject(list, constructor, 0);
                const auto array = service ? static_cast<jobjectArray>(vm->CallObjectMethod(service, enumerate)) : nullptr;
                if (!array || vm->ExceptionCheck())
                    return {};
                std::vector<Codec> result;
                const auto count = vm->GetArrayLength(array);
                for (jsize index = 0; index < count; ++index)
                {
                    if (vm->PushLocalFrame(8) < 0)
                        break;
                    const auto item = vm->GetObjectArrayElement(array, index);
                    if (item)
                        Append(item, result);
                    vm->ExceptionClear();
                    vm->PopLocalFrame(nullptr);
                }
                std::stable_partition(result.begin(), result.end(), [](const Codec& codec)
                {
                    return codec.Hardware;
                });
                return result;
            }

            /// Release class and method discovery references on the probe thread.
            ~Discovery()
            {
                if (vm)
                {
                    vm->ExceptionClear();
                    if (pushed)
                        vm->PopLocalFrame(nullptr);
                }
            }

        private:
            /// @param item MediaCodecInfo from the regular codec list.
            /// @param result AVC components in Android preference order.
            void Append(jobject item, std::vector<Codec>& result)
            {
                const auto array = static_cast<jobjectArray>(vm->CallObjectMethod(item, types));
                if (!array || vm->ExceptionCheck())
                    return;
                const auto count = vm->GetArrayLength(array);
                for (jsize index = 0; index < count; ++index)
                {
                    const auto mime = static_cast<jstring>(vm->GetObjectArrayElement(array, index));
                    const auto* text = mime ? vm->GetStringUTFChars(mime, nullptr) : nullptr;
                    if (!text)
                        return;
                    const bool supported = std::strcmp(text, "video/avc") == 0;
                    vm->ReleaseStringUTFChars(mime, text);
                    vm->DeleteLocalRef(mime);
                    if (!supported)
                        continue;
                    const bool writing = vm->CallBooleanMethod(item, encoder);
                    if (vm->ExceptionCheck())
                        return;
                    const bool hardware = vm->CallBooleanMethod(item, accelerated);
                    if (vm->ExceptionCheck())
                        return;
                    const auto label = static_cast<jstring>(vm->CallObjectMethod(item, name));
                    const auto* value = label ? vm->GetStringUTFChars(label, nullptr) : nullptr;
                    if (value)
                    {
                        result.push_back({ value, writing, hardware });
                        vm->ReleaseStringUTFChars(label, value);
                    }
                    break;
                }
            }

            JNIEnv* vm = static_cast<JNIEnv*>(foundry::host::platform::android::GetJNIEnvironment()); ///< Thread-local probe VM.
            bool pushed = false;                                                                      ///< Outer local reference frame was allocated.
            jmethodID name = nullptr;                                                                 ///< Component name.
            jmethodID encoder = nullptr;                                                              ///< Coding direction.
            jmethodID accelerated = nullptr;                                                          ///< Hardware capability.
            jmethodID types = nullptr;                                                                ///< Supported media types.
        };
    }

    std::span<const Codec> Codec::GetAvailable()
    {
        static const auto Devices = Discovery().Enumerate();
        return Devices;
    }
}
