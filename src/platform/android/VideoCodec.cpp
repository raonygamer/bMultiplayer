#include <multiplayer/platform/AVC.hpp>
#include <multiplayer/platform/android/Codec.hpp>
#include <multiplayer/platform/android/VideoCodec.hpp>

#include <android/native_window.h>
#include <media/NdkMediaCodec.h>

#include <algorithm>
#include <chrono>

namespace multiplayer::platform::android
{
    namespace
    {
        /// RAII owner for configuration blocks and output format announcements.
        using Format = std::unique_ptr<AMediaFormat, decltype(&AMediaFormat_delete)>;

        /// A hardware or software system encoder writing directly from the projection surface.
        class Compressor final : public VideoEncoder
        {
        public:
            /// @param implementation Candidate system codec.
            explicit Compressor(const Codec& implementation) :
                codec(AMediaCodec_createCodecByName(implementation.Name.c_str())),
                hardware(implementation.Hardware)
            {
            }

            ~Compressor() override
            {
                if (codec)
                {
                    if (started)
                        AMediaCodec_stop(codec);
                    AMediaCodec_delete(codec);
                }
                if (surface)
                    ANativeWindow_release(surface);
            }

            /// @param quality Negotiated dimensions, frame cap and rate control.
            /// @param constant Whether to prefer constant bitrate on this attempt.
            /// @return Whether an input surface is ready for the existing projection grant.
            bool Start(ShareQuality quality, bool constant)
            {
                Format format(AMediaFormat_new(), AMediaFormat_delete);
                if (!codec || !format)
                    return false;
                auto* settings = format.get();
                AMediaFormat_setString(settings, AMEDIAFORMAT_KEY_MIME, "video/avc");
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_WIDTH, quality.Width);
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_HEIGHT, quality.Height);
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_FRAME_RATE, quality.Rate);
                AMediaFormat_setFloat(settings, AMEDIAFORMAT_KEY_MAX_FPS_TO_ENCODER, static_cast<float>(quality.Rate));
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_BIT_RATE, quality.GetBitrate());
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_I_FRAME_INTERVAL, 2);
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_PROFILE, 1);               // AVCProfileBaseline.
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_COLOR_FORMAT, 0x7F000789); // COLOR_FormatSurface.
                AMediaFormat_setInt64(settings, AMEDIAFORMAT_KEY_REPEAT_PREVIOUS_FRAME_AFTER, 250000);
                if (constant)
                {
                    AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_BITRATE_MODE, 2);
                    AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_PRIORITY, 0);
                }
                if (AMediaCodec_configure(codec, settings, nullptr, nullptr, AMEDIACODEC_CONFIGURE_FLAG_ENCODE) != AMEDIA_OK ||
                    AMediaCodec_createInputSurface(codec, &surface) != AMEDIA_OK || !surface)
                    return false;
                started = AMediaCodec_start(codec) == AMEDIA_OK;
                return started;
            }

            ANativeWindow* GetSurface() const noexcept override
            {
                return surface;
            }

            const char* GetName() const noexcept override
            {
                return hardware ? "MEDIACODEC" : "SOFTWARE";
            }

            bool Poll(ScreenSource& owner) override
            {
                const auto now = std::chrono::steady_clock::now();
                if (owner.TakeKeyframe() || now >= refresh)
                {
                    Format command(AMediaFormat_new(), AMediaFormat_delete);
                    if (command)
                    {
                        AMediaFormat_setInt32(command.get(), "request-sync", 0);
                        AMediaCodec_setParameters(codec, command.get());
                    }
                    refresh = now + std::chrono::seconds(2);
                }
                AMediaCodecBufferInfo info = {};
                const auto index = AMediaCodec_dequeueOutputBuffer(codec, &info, 8000);
                if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER || index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
                    return now < deadline;
                if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED)
                {
                    Format format(AMediaCodec_getOutputFormat(codec), AMediaFormat_delete);
                    if (!format)
                        return false;
                    for (auto* field : { AMEDIAFORMAT_KEY_CSD_0, AMEDIAFORMAT_KEY_CSD_1 })
                    {
                        void* data = nullptr;
                        std::size_t size = 0;
                        if (AMediaFormat_getBuffer(format.get(), field, &data, &size) && data && !stream.Configure({ static_cast<const std::byte*>(data), size }))
                            return false;
                    }
                    return true;
                }
                if (index < 0)
                    return false;
                std::size_t capacity = 0;
                const auto* bytes = AMediaCodec_getOutputBuffer(codec, index, &capacity);
                // Android NDK API 31–35 only guarantees the size in BufferInfo. The returned pointer already includes the offset.
                bool valid = bytes && info.size > 0 && static_cast<std::size_t>(info.size) <= ScreenShare::Limit && !(info.flags & AMEDIACODEC_BUFFER_FLAG_END_OF_STREAM);
                if (valid)
                {
                    const std::span sample(reinterpret_cast<const std::byte*>(bytes), static_cast<std::size_t>(info.size));
                    valid = Consume(owner, sample, info.flags);
                }
                AMediaCodec_releaseOutputBuffer(codec, index, false);
                if (valid)
                    deadline = now + std::chrono::seconds(8);
                return valid;
            }

        private:
            /// @param owner Authorized source receiving complete access units only.
            /// @param bytes One encoder output or partial sample.
            /// @param flags System configuration and fragment indicators.
            /// @return Whether configuration and media remain valid for this encoder.
            bool Consume(ScreenSource& owner, std::span<const std::byte> bytes, std::uint32_t flags)
            {
                if (flags & AMEDIACODEC_BUFFER_FLAG_CODEC_CONFIG)
                    return stream.Configure(bytes);
                if (partial.empty() && !(flags & AMEDIACODEC_BUFFER_FLAG_PARTIAL_FRAME))
                    return stream.Publish(owner, bytes);
                if (partial.size() + bytes.size() > ScreenShare::Limit)
                    return false;
                partial.insert(partial.end(), bytes.begin(), bytes.end());
                if (flags & AMEDIACODEC_BUFFER_FLAG_PARTIAL_FRAME)
                    return true;
                const auto result = stream.Publish(owner, partial);
                partial.clear();
                return result;
            }

            AMediaCodec* codec;                                                                                          ///< Active component selected from the public codec list.
            const bool hardware;                                                                                         ///< Mirrors Android's capability classification.
            ANativeWindow* surface = nullptr;                                                                            ///< Encoder-owned buffer queue. No CPU screen readback.
            AVC stream;                                                                                                  ///< Annex B parameter cache.
            std::vector<std::byte> partial;                                                                              ///< Allocated only for a codec returning fragmented samples.
            bool started = false;                                                                                        ///< Whether stop is required before deleting the codec.
            std::chrono::steady_clock::time_point refresh = {};                                                          ///< Periodic IDR deadline even on static windows.
            std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8); ///< Fallback on a stalled encoder.
        };
    }

    ScreenFeatures VideoEncoder::Probe()
    {
        ScreenFeatures features;
        for (const auto& device : Codec::GetAvailable())
        {
            features.Capture |= device.Encode;
            features.Decode |= !device.Encode;
        }
        return features;
    }

    std::unique_ptr<VideoEncoder> VideoEncoder::Open(ShareQuality quality, std::size_t& first)
    {
        const auto devices = Codec::GetAvailable();
        while (first < devices.size())
        {
            const auto& driver = devices[first++];
            if (!driver.Encode)
                continue;
            for (bool constant : { true, false })
            {
                auto encoder = std::make_unique<Compressor>(driver);
                if (encoder->Start(quality, constant))
                    return encoder;
            }
        }
        return {};
    }
}
