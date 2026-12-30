#include <multiplayer/platform/ScreenSource.hpp>
#include <multiplayer/platform/android/Codec.hpp>
#include <multiplayer/platform/android/VideoPlanes.hpp>

#include <media/NdkImageReader.h>
#include <media/NdkMediaCodec.h>

#include <chrono>
#include <cstring>
#include <thread>

namespace multiplayer::platform
{
    namespace
    {
        /// Bounded native format storage.
        using Format = std::unique_ptr<AMediaFormat, decltype(&AMediaFormat_delete)>;

        /// @param image Acquired YUV420 picture.
        /// @param index Luma, Cb or Cr plane.
        /// @param crop Visible portion of the allocation.
        /// @param plane Receives the validated pointer to the first displayed sample.
        /// @return False for a non-CPU-accessible plane or invalid crop.
        bool Map(AImage* image, int index, const AImageCropRect& crop, android::Plane& plane)
        {
            std::uint8_t* data = nullptr;
            int bytes = 0;
            if (AImage_getPlaneData(image, index, &data, &bytes) != AMEDIA_OK || !data || bytes <= 0 ||
                AImage_getPlaneRowStride(image, index, &plane.Row) != AMEDIA_OK || plane.Row <= 0 ||
                AImage_getPlanePixelStride(image, index, &plane.Pixel) != AMEDIA_OK || plane.Pixel <= 0)
                return false;
            const auto ratio = index == 0 ? 1 : 2;
            const auto offset = static_cast<std::size_t>(crop.top / ratio) * plane.Row + static_cast<std::size_t>(crop.left / ratio) * plane.Pixel;
            if (offset >= static_cast<std::size_t>(bytes))
                return false;
            plane.Data = data + offset;
            plane.Size = bytes - offset;
            return true;
        }

        /// Surface output uses the actual plane layout supplied by Android. A standard byte buffer is a fallback.
        class Component final
        {
        public:
            /// @param options Negotiated dimensions and cadence.
            explicit Component(ShareQuality options) :
                quality(options)
            {
            }

            /// Stop writing to the native surface before deleting it.
            ~Component()
            {
                if (codec)
                {
                    if (started)
                        AMediaCodec_stop(codec);
                    AMediaCodec_delete(codec);
                }
                if (reader)
                    AImageReader_delete(reader);
            }

            /// @param device Selected H.264 component.
            /// @param surface Prefer a stride-aware Android ImageReader.
            /// @return Whether decoding can begin with the current IDR.
            bool Start(const android::Codec& device, bool surface)
            {
                codec = AMediaCodec_createCodecByName(device.Name.c_str());
                Format format(AMediaFormat_new(), AMediaFormat_delete);
                if (!codec || !format)
                    return false;
                auto* settings = format.get();
                AMediaFormat_setString(settings, AMEDIAFORMAT_KEY_MIME, "video/avc");
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_WIDTH, quality.Width);
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_HEIGHT, quality.Height);
                AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_MAX_INPUT_SIZE, ScreenShare::Limit);
                ANativeWindow* target = nullptr;
                if (surface)
                {
                    AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_LOW_LATENCY, 1);
                    if (AImageReader_new(quality.Width, quality.Height, AIMAGE_FORMAT_YUV_420_888, 3, &reader) != AMEDIA_OK ||
                        AImageReader_getWindow(reader, &target) != AMEDIA_OK || !target)
                        return false;
                }
                else
                    AMediaFormat_setInt32(settings, AMEDIAFORMAT_KEY_COLOR_FORMAT, 19); // COLOR_FormatYUV420Planar.
                if (AMediaCodec_configure(codec, settings, target, nullptr, 0) != AMEDIA_OK)
                    return false;
                started = AMediaCodec_start(codec) == AMEDIA_OK;
                return started;
            }

            /// @param sample A single validated Annex B picture.
            /// @param bgra Reusable buffer for the native texture uploader.
            /// @return Whether decoding succeeded or the component is still buffering its initial frame.
            bool Decode(std::span<const std::byte> sample, std::vector<std::byte>& bgra)
            {
                const auto input = AMediaCodec_dequeueInputBuffer(codec, 5000);
                if (input < 0)
                    return false;
                std::size_t size = 0;
                auto* destination = AMediaCodec_getInputBuffer(codec, input, &size);
                if (!destination || size < sample.size())
                    return false;
                std::memcpy(destination, sample.data(), sample.size());
                const auto timestamp = number++ * 1000000 / quality.Rate;
                if (AMediaCodec_queueInputBuffer(codec, input, 0, sample.size(), timestamp, 0) != AMEDIA_OK)
                    return false;
                for (int attempt = 0; attempt < 4; ++attempt)
                {
                    AMediaCodecBufferInfo info = {};
                    const auto index = AMediaCodec_dequeueOutputBuffer(codec, &info, number == 1 ? 24000 : 6000);
                    if (index == AMEDIACODEC_INFO_OUTPUT_FORMAT_CHANGED)
                    {
                        if (!ReadFormat())
                            return false;
                        continue;
                    }
                    if (index == AMEDIACODEC_INFO_OUTPUT_BUFFERS_CHANGED)
                        continue;
                    if (index == AMEDIACODEC_INFO_TRY_AGAIN_LATER)
                    {
                        bgra.clear();
                        return ++pending <= 4;
                    }
                    if (index < 0)
                        return false;
                    pending = 0;
                    if (reader)
                    {
                        if (AMediaCodec_releaseOutputBuffer(codec, index, true) != AMEDIA_OK)
                            return false;
                        return ReadSurface(bgra);
                    }
                    const bool converted = ReadBuffer(index, info.size, bgra);
                    AMediaCodec_releaseOutputBuffer(codec, index, false);
                    return converted;
                }
                return false;
            }

        private:
            /// @return Whether the platform retained the announced dimensions and a readable format.
            bool ReadFormat()
            {
                Format format(AMediaCodec_getOutputFormat(codec), AMediaFormat_delete);
                if (!format)
                    return false;
                auto get = [&](const char* key, int initial)
                {
                    int value = 0;
                    return AMediaFormat_getInt32(format.get(), key, &value) ? value : initial;
                };
                const auto width = get(AMEDIAFORMAT_KEY_WIDTH, quality.Width);
                const auto height = get(AMEDIAFORMAT_KEY_HEIGHT, quality.Height);
                if (width < quality.Width || width > quality.Width + 128 || height < quality.Height || height > quality.Height + 128)
                    return false;
                planes.HD = get(AMEDIAFORMAT_KEY_COLOR_STANDARD, 0) == 1;
                planes.Full = get(AMEDIAFORMAT_KEY_COLOR_RANGE, 0) == 1;
                stride = get(AMEDIAFORMAT_KEY_STRIDE, width);
                rows = get(AMEDIAFORMAT_KEY_SLICE_HEIGHT, height);
                formatID = get(AMEDIAFORMAT_KEY_COLOR_FORMAT, 0);
                return reader || ((formatID == 19 || formatID == 21) && stride >= width && stride <= width + 512 && rows >= height && rows <= height + 512);
            }

            /// @param bgra Converted output, written only after a complete surface arrives.
            /// @return Whether Android supplied three readable YUV420 planes.
            bool ReadSurface(std::vector<std::byte>& bgra)
            {
                AImage* raw = nullptr;
                for (int poll = 0; poll < 16; ++poll)
                {
                    const auto status = AImageReader_acquireLatestImage(reader, &raw);
                    if (status == AMEDIA_OK)
                        break;
                    if (status != AMEDIA_IMGREADER_NO_BUFFER_AVAILABLE)
                        return false;
                    std::this_thread::sleep_for(std::chrono::microseconds(250));
                }
                std::unique_ptr<AImage, decltype(&AImage_delete)> image(raw, AImage_delete);
                AImageCropRect crop = {};
                return image && AImage_getCropRect(image.get(), &crop) == AMEDIA_OK &&
                       crop.left >= 0 && crop.top >= 0 && crop.right - crop.left == quality.Width && crop.bottom - crop.top == quality.Height &&
                       Map(image.get(), 0, crop, planes.Luma) && Map(image.get(), 1, crop, planes.Blue) && Map(image.get(), 2, crop, planes.Red) &&
                       planes.Convert(quality, bgra);
            }

            /// @param index Native byte-buffer index.
            /// @param bytes Valid data length reported by the decoder.
            /// @param bgra Converted output.
            /// @return False for any unrecognized vendor layout.
            bool ReadBuffer(std::size_t index, int bytes, std::vector<std::byte>& bgra)
            {
                std::size_t capacity = 0;
                const auto* data = AMediaCodec_getOutputBuffer(codec, index, &capacity);
                const auto ySize = static_cast<std::size_t>(stride) * rows;
                if (!data || !ySize || bytes < 0 || static_cast<std::size_t>(bytes) < ySize + ySize / 2)
                    return false;
                planes.Luma = { data, ySize, stride, 1 };
                if (formatID == 19)
                {
                    planes.Blue = { data + ySize, ySize / 4, stride / 2, 1 };
                    planes.Red = { data + ySize + ySize / 4, ySize / 4, stride / 2, 1 };
                }
                else
                {
                    planes.Blue = { data + ySize, ySize / 2, stride, 2 };
                    planes.Red = { data + ySize + 1, ySize / 2 - 1, stride, 2 };
                }
                return planes.Convert(quality, bgra);
            }

            const ShareQuality quality;     ///< Maximum surface allocation.
            AMediaCodec* codec = nullptr;   ///< Selected component.
            AImageReader* reader = nullptr; ///< Readable surface, absent for planar fallback.
            android::VideoPlanes planes;    ///< Valid only while the output buffer is held.
            bool started = false;           ///< Codec is in executing state.
            std::uint64_t number = 0;       ///< Monotonic codec timestamp.
            int pending = 0;                ///< Frames without output.
            int stride = 0;                 ///< Byte-buffer pitch.
            int rows = 0;                   ///< Byte-buffer aligned height.
            int formatID = 0;               ///< Standard planar or semiplanar output.
        };

        /// Candidate fallback is attempted at a complete keyframe only.
        class Decoder final : public VideoDecoder
        {
        public:
            /// @param options Dimensions fixed by the negotiated stream.
            explicit Decoder(ShareQuality options) :
                quality(options)
            {
            }

            bool Decode(std::span<const std::byte> annexB, std::vector<std::byte>& bgra) override
            {
                if (component && component->Decode(annexB, bgra))
                    return true;
                if (!IsScreenFrame(annexB, true, quality))
                    return false;
                const auto devices = android::Codec::GetAvailable();
                while (candidate < devices.size() * 2)
                {
                    const auto& device = devices[candidate / 2];
                    const bool surface = !(candidate++ & 1);
                    if (device.Encode)
                        continue;
                    component.reset();
                    component = std::make_unique<Component>(quality);
                    if (component->Start(device, surface) && component->Decode(annexB, bgra))
                        return true;
                }
                return false;
            }

        private:
            const ShareQuality quality;           ///< Validated dimensions and cadence.
            std::size_t candidate = 0;            ///< Next codec and surface pair.
            std::unique_ptr<Component> component; ///< Current decode pipeline.
        };
    }

    std::unique_ptr<VideoDecoder> VideoDecoder::Open(ShareQuality quality)
    {
        if (!quality.IsValid())
            return {};
        return std::make_unique<Decoder>(quality);
    }
}
