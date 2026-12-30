#include <multiplayer/platform/posix/CodecAdapter.hpp>
#include <multiplayer/platform/posix/MediaLibrary.hpp>

extern "C"
{
#include <libavcodec/avcodec.h>
#include <libavutil/hwcontext.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <string_view>

static_assert(LIBAVCODEC_VERSION_MAJOR == MULTIPLAYER_CODEC_ABI);

namespace multiplayer::platform
{
    namespace
    {
        /// Resolve each major separately. Using a different AVCodecContext layout can corrupt memory.
        struct FFmpeg
        {
            posix::MediaLibrary Codecs = posix::MediaLibrary("libavcodec.so." AV_STRINGIFY(LIBAVCODEC_VERSION_MAJOR));                                  ///< Codec ABI.
            posix::MediaLibrary Utilities = posix::MediaLibrary("libavutil.so." AV_STRINGIFY(LIBAVUTIL_VERSION_MAJOR));                                 ///< Frame ABI.
            posix::MediaLibrary Scale = posix::MediaLibrary("libswscale.so." AV_STRINGIFY(LIBSWSCALE_VERSION_MAJOR));                                   ///< Conversion ABI.
            decltype(&avcodec_find_encoder_by_name) FindEncoder = Codecs.Bind<decltype(&avcodec_find_encoder_by_name)>("avcodec_find_encoder_by_name"); ///< avcodec_find_encoder_by_name entry point.
            decltype(&avcodec_find_decoder) FindDecoder = Codecs.Bind<decltype(&avcodec_find_decoder)>("avcodec_find_decoder");                         ///< avcodec_find_decoder entry point.
            decltype(&avcodec_alloc_context3) Context = Codecs.Bind<decltype(&avcodec_alloc_context3)>("avcodec_alloc_context3");                       ///< avcodec_alloc_context3 entry point.
            decltype(&avcodec_free_context) FreeContext = Codecs.Bind<decltype(&avcodec_free_context)>("avcodec_free_context");                         ///< avcodec_free_context entry point.
            decltype(&avcodec_open2) Open = Codecs.Bind<decltype(&avcodec_open2)>("avcodec_open2");                                                     ///< avcodec_open2 entry point.
            decltype(&av_packet_alloc) Packet = Codecs.Bind<decltype(&av_packet_alloc)>("av_packet_alloc");                                             ///< av_packet_alloc entry point.
            decltype(&av_packet_unref) ClearPacket = Codecs.Bind<decltype(&av_packet_unref)>("av_packet_unref");                                        ///< av_packet_unref entry point.
            decltype(&av_packet_free) FreePacket = Codecs.Bind<decltype(&av_packet_free)>("av_packet_free");                                            ///< av_packet_free entry point.
            decltype(&av_new_packet) AllocatePacket = Codecs.Bind<decltype(&av_new_packet)>("av_new_packet");                                           ///< av_new_packet entry point.
            decltype(&avcodec_send_packet) SendPacket = Codecs.Bind<decltype(&avcodec_send_packet)>("avcodec_send_packet");                             ///< avcodec_send_packet entry point.
            decltype(&avcodec_receive_packet) ReceivePacket = Codecs.Bind<decltype(&avcodec_receive_packet)>("avcodec_receive_packet");                 ///< avcodec_receive_packet entry point.
            decltype(&avcodec_send_frame) SendFrame = Codecs.Bind<decltype(&avcodec_send_frame)>("avcodec_send_frame");                                 ///< avcodec_send_frame entry point.
            decltype(&avcodec_receive_frame) ReceiveFrame = Codecs.Bind<decltype(&avcodec_receive_frame)>("avcodec_receive_frame");                     ///< avcodec_receive_frame entry point.
            decltype(&av_opt_set) Set = Utilities.Bind<decltype(&av_opt_set)>("av_opt_set");                                                            ///< av_opt_set entry point.
            decltype(&av_frame_alloc) Frame = Utilities.Bind<decltype(&av_frame_alloc)>("av_frame_alloc");                                              ///< av_frame_alloc entry point.
            decltype(&av_frame_get_buffer) AllocateFrame = Utilities.Bind<decltype(&av_frame_get_buffer)>("av_frame_get_buffer");                       ///< av_frame_get_buffer entry point.
            decltype(&av_frame_make_writable) Write = Utilities.Bind<decltype(&av_frame_make_writable)>("av_frame_make_writable");                      ///< av_frame_make_writable entry point.
            decltype(&av_frame_unref) ClearFrame = Utilities.Bind<decltype(&av_frame_unref)>("av_frame_unref");                                         ///< av_frame_unref entry point.
            decltype(&av_frame_free) FreeFrame = Utilities.Bind<decltype(&av_frame_free)>("av_frame_free");                                             ///< av_frame_free entry point.
            decltype(&av_hwdevice_ctx_create) Device = Utilities.Bind<decltype(&av_hwdevice_ctx_create)>("av_hwdevice_ctx_create");                     ///< av_hwdevice_ctx_create entry point.
            decltype(&av_hwframe_ctx_alloc) Frames = Utilities.Bind<decltype(&av_hwframe_ctx_alloc)>("av_hwframe_ctx_alloc");                           ///< av_hwframe_ctx_alloc entry point.
            decltype(&av_hwframe_ctx_init) Initialize = Utilities.Bind<decltype(&av_hwframe_ctx_init)>("av_hwframe_ctx_init");                          ///< av_hwframe_ctx_init entry point.
            decltype(&av_hwframe_get_buffer) Surface = Utilities.Bind<decltype(&av_hwframe_get_buffer)>("av_hwframe_get_buffer");                       ///< av_hwframe_get_buffer entry point.
            decltype(&av_hwframe_transfer_data) Transfer = Utilities.Bind<decltype(&av_hwframe_transfer_data)>("av_hwframe_transfer_data");             ///< av_hwframe_transfer_data entry point.
            decltype(&av_buffer_unref) Release = Utilities.Bind<decltype(&av_buffer_unref)>("av_buffer_unref");                                         ///< av_buffer_unref entry point.
            decltype(&sws_getCachedContext) Scaler = Scale.Bind<decltype(&sws_getCachedContext)>("sws_getCachedContext");                               ///< sws_getCachedContext entry point.
            decltype(&sws_scale) Convert = Scale.Bind<decltype(&sws_scale)>("sws_scale");                                                               ///< sws_scale entry point.
            decltype(&sws_freeContext) FreeScaler = Scale.Bind<decltype(&sws_freeContext)>("sws_freeContext");                                          ///< sws_freeContext entry point.

            /// @return True only when all required symbols have resolved.
            bool Ready() const noexcept
            {
                return Codecs.IsAvailable() && Utilities.IsAvailable() && Scale.IsAvailable();
            }
        };

        /// @return Shared immutable FFmpeg entry points. First used by the capability probe.
        const FFmpeg& Library()
        {
            static const FFmpeg Functions;
            return Functions;
        }

        /// FFmpeg resources bound to a single worker thread.
        struct Stream
        {
            /// @param options Canvas and encoding target.
            explicit Stream(ShareQuality options) :
                quality(options)
            {
            }

            const ShareQuality quality; ///< Dimensions and cadence stay fixed for one reference chain.

            /// Release all frame references before the codec and its driver.
            ~Stream()
            {
                api.FreePacket(&packet);
                api.FreeFrame(&picture);
                api.FreeFrame(&transfer);
                api.FreeContext(&context);
                api.FreeScaler(scaler);
            }

            /// @param codec A decoder or encoder selected by name.
            /// @return Whether packet, frame and codec storage were allocated.
            bool Allocate(const AVCodec* codec)
            {
                if (!codec)
                    return false;
                context = api.Context(codec);
                picture = api.Frame();
                transfer = api.Frame();
                packet = api.Packet();
                if (!context || !picture || !transfer || !packet)
                    return false;
                context->width = quality.Width;
                context->height = quality.Height;
                context->thread_count = 1;
                return true;
            }

            const FFmpeg& api = Library();     ///< System module functions.
            AVCodecContext* context = nullptr; ///< One encoder or decoder.
            AVFrame* picture = nullptr;        ///< Frame supplied to or returned by the codec.
            AVFrame* transfer = nullptr;       ///< Staging plane for a hardware codec.
            AVPacket* packet = nullptr;        ///< Compressed access unit.
            SwsContext* scaler = nullptr;      ///< Cached converter for the current input format.
        };

        /// Try hardware before an in-process software codec. Each candidate owns its own settings.
        constexpr std::array Encoders = { "h264_vaapi", "h264_nvenc", "libx264", "libopenh264" };

        /// One low-delay H.264 encoder. Scale directly into its 4:2:0 input to avoid an intermediate RGB copy.
        class Compressor final : private Stream
        {
        public:
            /// @param options Chosen canvas and cadence.
            explicit Compressor(ShareQuality options) :
                Stream(options)
            {
            }

            /// @param name Candidate encoder.
            /// @return Whether the system supports the requested constrained baseline mode.
            bool Open(const char* name)
            {
                const auto* codec = api.FindEncoder(name);
                if (!Allocate(codec))
                    return false;
                const std::string_view backend(name);
                context->time_base = { 1, quality.Rate };
                context->framerate = { quality.Rate, 1 };
                context->gop_size = 2 * quality.Rate;
                context->max_b_frames = 0;
                context->bit_rate = quality.GetBitrate();
                context->rc_max_rate = context->bit_rate;
                context->rc_buffer_size = std::min(3000000, quality.GetBitrate() * 2 / 5);
                context->pix_fmt = AV_PIX_FMT_YUV420P;
                context->flags |= AV_CODEC_FLAG_LOW_DELAY;
                if (backend == "h264_vaapi")
                {
                    if (!InitializeVAAPI())
                        return false;
                    Set("profile", "constrained_baseline");
                    Set("coder", "cavlc");
                    Set("async_depth", "1");
                    Set("rc_mode", "CBR");
                }
                else if (backend == "h264_nvenc")
                {
                    Set("profile", "baseline");
                    Set("preset", "p3");
                    Set("tune", "ull");
                    Set("zerolatency", "1");
                    Set("delay", "0");
                    Set("forced-idr", "1");
                }
                else if (backend == "libx264")
                {
                    Set("profile", "baseline");
                    Set("preset", "veryfast");
                    Set("tune", "zerolatency");
                    Set("forced-idr", "1");
                    Set("x264-params", "annexb=1:repeat-headers=1:scenecut=0");
                }
                else
                    Set("profile", "constrained_baseline");
                if (api.Open(context, codec, nullptr) < 0)
                    return false;
                picture->width = context->width;
                picture->height = context->height;
                picture->format = context->hw_frames_ctx ? AV_PIX_FMT_NV12 : context->pix_fmt;
                return api.AllocateFrame(picture, 32) == 0;
            }

            /// @param input New frame, or null to refresh the most recent one.
            /// @param key Request an IDR with SPS and PPS.
            /// @param bytes One Annex B packet.
            /// @param independent Whether this frame is self-contained.
            /// @return True on an encoded or buffered frame.
            bool Encode(const posix::Surface* input, bool key, std::vector<std::byte>& bytes, bool& independent)
            {
                bytes.clear();
                if (input && !Convert(*input))
                    return false;
                if (!canvasWidth)
                    return true;
                auto* frame = picture;
                if (context->hw_frames_ctx)
                {
                    api.ClearFrame(transfer);
                    if (api.Surface(context->hw_frames_ctx, transfer, 0) < 0 || api.Transfer(transfer, picture, 0) < 0)
                        return false;
                    frame = transfer;
                }
                frame->pts = time++;
                frame->pict_type = key ? AV_PICTURE_TYPE_I : AV_PICTURE_TYPE_NONE;
                if (api.SendFrame(context, frame) < 0)
                    return false;
                api.ClearPacket(packet);
                const auto result = api.ReceivePacket(context, packet);
                if (result == AVERROR(EAGAIN))
                    return ++pending < 4;
                if (result < 0 || packet->size <= 0 || static_cast<std::size_t>(packet->size) > ScreenShare::Limit)
                    return false;
                pending = 0;
                independent = (packet->flags & AV_PKT_FLAG_KEY) != 0;
                const auto* first = reinterpret_cast<std::byte*>(packet->data);
                bytes.assign(first, first + packet->size);
                return IsScreenFrame(bytes, independent, quality);
            }

        private:
            /// @param option Codec-specific option.
            /// @param value Requested setting. The emitted parameter sets determine final compatibility.
            void Set(const char* option, const char* value)
            {
                api.Set(context->priv_data, option, value, 0);
            }

            /// @return Whether a VAAPI device and reusable pool of NV12 surfaces are available.
            bool InitializeVAAPI()
            {
                AVBufferRef* device = nullptr;
                if (api.Device(&device, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0) < 0)
                    return false;
                context->hw_frames_ctx = api.Frames(device);
                api.Release(&device);
                if (!context->hw_frames_ctx)
                    return false;
                auto* frames = reinterpret_cast<AVHWFramesContext*>(context->hw_frames_ctx->data);
                frames->format = AV_PIX_FMT_VAAPI;
                frames->sw_format = AV_PIX_FMT_NV12;
                frames->width = context->width;
                frames->height = context->height;
                frames->initial_pool_size = 4;
                context->pix_fmt = frames->format;
                return api.Initialize(context->hw_frames_ctx) == 0;
            }

            /// @param input Validated selected surface. Respect its stride and preserve the aspect ratio.
            /// @return Whether the cached YUV picture is ready for immediate submission.
            bool Convert(const posix::Surface& input)
            {
                if (!input.Data || input.Width < 1 || input.Width > 16384 || input.Height < 1 || input.Height > 16384 || input.Stride < 4 * input.Width)
                    return false;
                const auto width = std::clamp(context->height * input.Width / input.Height, 2, context->width) & ~1;
                const auto height = std::clamp(context->width * input.Height / input.Width, 2, context->height) & ~1;
                const auto format = input.BlueFirst ? AV_PIX_FMT_BGRA : AV_PIX_FMT_RGBA;
                scaler = api.Scaler(scaler, input.Width, input.Height, format, width, height, static_cast<AVPixelFormat>(picture->format), SWS_BILINEAR, nullptr, nullptr, nullptr);
                if (!scaler || api.Write(picture) < 0)
                    return false;
                const int x = ((context->width - width) / 2) & ~1;
                const int y = ((context->height - height) / 2) & ~1;
                std::uint8_t* planes[4] = {};
                const bool planar = picture->format == AV_PIX_FMT_YUV420P;
                for (int plane = 0; plane < (planar ? 3 : 2); ++plane)
                {
                    if (width != canvasWidth || height != canvasHeight)
                    {
                        const auto rows = plane ? context->height / 2 : context->height;
                        std::memset(picture->data[plane], plane ? 128 : 16, rows * picture->linesize[plane]);
                    }
                    planes[plane] = picture->data[plane] + (plane ? y / 2 : y) * picture->linesize[plane] + (plane && planar ? x / 2 : x);
                }
                canvasWidth = width;
                canvasHeight = height;
                const std::uint8_t* source[4] = { input.Data };
                int strides[4] = { input.Stride };
                return api.Convert(scaler, source, strides, 0, input.Height, planes, picture->linesize) == height;
            }

            int canvasWidth = 0;   ///< Width of the letterboxed content.
            int canvasHeight = 0;  ///< Height of the letterboxed content.
            std::int64_t time = 0; ///< Monotonic frame index for rate control.
            int pending = 0;       ///< Detect encoders that silently buffer through a low-delay request.
        };

        /// Fall through to the next viable codec if a driver rejects the first frame or its output is incompatible.
        class Encoder final : public posix::VideoEncoder
        {
        public:
            /// @param options Canvas and cadence retained across fallback.
            explicit Encoder(ShareQuality options) :
                quality(options)
            {
            }

            /// @return Whether another codec opened with the required settings.
            bool Next()
            {
                while (index < Encoders.size())
                {
                    stream = std::make_unique<Compressor>(quality);
                    if (stream->Open(Encoders[index++]))
                        return true;
                }
                return false;
            }

            const char* GetName() const noexcept override
            {
                if (index == 1)
                    return "VAAPI";
                if (index == 2)
                    return "NVENC";
                return "SOFTWARE";
            }

            bool Encode(const posix::Surface* surface, bool key, std::vector<std::byte>& packet, bool& independent) override
            {
                while (!stream->Encode(surface, key, packet, independent))
                {
                    if (!Next())
                        return false;
                    key = true;
                }
                return true;
            }

        private:
            const ShareQuality quality;         ///< Requested encoding target.
            std::size_t index = 0;              ///< Next backend to attempt.
            std::unique_ptr<Compressor> stream; ///< Selected codec and staging frames.
        };

        /// H.264 decoder with bounded picture dimensions, no frame threading and a shared BGRA conversion path.
        class Decoder final : public VideoDecoder, private Stream
        {
        public:
            /// @param options Accepted canvas and cadence.
            explicit Decoder(ShareQuality options) :
                Stream(options)
            {
            }

            /// @return Whether an H.264 decoder opened, with hardware acceleration where supported.
            bool Initialize()
            {
                const auto* codec = api.FindDecoder(AV_CODEC_ID_H264);
                if (!Allocate(codec))
                    return false;
                context->max_pixels = quality.Width * ((quality.Height + 63) & ~63);
                context->flags |= AV_CODEC_FLAG_LOW_DELAY;
                if (!HardwareFailed && api.Device(&context->hw_device_ctx, AV_HWDEVICE_TYPE_VAAPI, nullptr, nullptr, 0) >= 0)
                    context->get_format = Select;
                return api.Open(context, codec, nullptr) == 0;
            }

            bool Decode(std::span<const std::byte> annexB, std::vector<std::byte>& bgra) override
            {
                api.ClearPacket(packet);
                if (api.AllocatePacket(packet, static_cast<int>(annexB.size())) < 0)
                    return false;
                std::memcpy(packet->data, annexB.data(), annexB.size());
                if (api.SendPacket(context, packet) < 0)
                    return Fail();
                api.ClearFrame(picture);
                const int result = api.ReceiveFrame(context, picture);
                if (result == AVERROR(EAGAIN))
                {
                    bgra.clear();
                    return ++pending < 4;
                }
                if (result < 0 || picture->width != quality.Width || picture->height != quality.Height)
                    return Fail();
                pending = 0;
                auto* image = picture;
                if (picture->format == AV_PIX_FMT_VAAPI)
                {
                    api.ClearFrame(transfer);
                    if (api.Transfer(transfer, picture, 0) < 0)
                        return Fail();
                    image = transfer;
                }
                if (image->format != AV_PIX_FMT_YUV420P && image->format != AV_PIX_FMT_NV12 && image->format != AV_PIX_FMT_YUVJ420P)
                    return Fail();
                const auto width = quality.Width;
                const auto height = quality.Height;
                scaler = api.Scaler(scaler, width, height, static_cast<AVPixelFormat>(image->format), width, height, AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
                if (!scaler)
                    return false;
                bgra.resize(width * height * 4);
                std::uint8_t* planes[4] = { reinterpret_cast<std::uint8_t*>(bgra.data()) };
                int strides[4] = { width * 4 };
                return api.Convert(scaler, image->data, image->linesize, 0, height, planes, strides) == height;
            }

        private:
            /// @param options Decoder-supported hardware and host formats.
            /// @return VAAPI if available, otherwise the negotiated 8-bit software format.
            static AVPixelFormat Select(AVCodecContext*, const AVPixelFormat* options)
            {
                auto software = AV_PIX_FMT_NONE;
                for (; *options != AV_PIX_FMT_NONE; ++options)
                {
                    if (*options == AV_PIX_FMT_VAAPI)
                        return *options;
                    if (*options == AV_PIX_FMT_YUV420P || *options == AV_PIX_FMT_YUVJ420P)
                        software = *options;
                }
                return software;
            }

            /// @return False. A driver that failed to download a frame is bypassed for the next decoder.
            bool Fail()
            {
                if (context->hw_device_ctx)
                    HardwareFailed = true;
                return false;
            }

            static inline std::atomic<bool> HardwareFailed = false; ///< Retry in software after an incompatible device.
            int pending = 0;                                        ///< Bound decoder buffering.
        };
    }

    template <>
    posix::CodecAdapter posix::LoadCodec<LIBAVCODEC_VERSION_MAJOR>()
    {
        const auto& api = Library();
        if (!api.Ready())
            return {};
        CodecAdapter factories;
        if (std::ranges::any_of(Encoders, [&](const auto* name)
        {
            return api.FindEncoder(name) != nullptr;
        }))
        {
            factories.Encode = [](ShareQuality quality) -> std::unique_ptr<VideoEncoder>
            {
                auto result = std::make_unique<Encoder>(quality);
                if (!result->Next())
                    return {};
                return result;
            };
        }
        if (api.FindDecoder(AV_CODEC_ID_H264))
        {
            factories.Decode = [](ShareQuality quality) -> std::unique_ptr<VideoDecoder>
            {
                auto result = std::make_unique<Decoder>(quality);
                if (!result->Initialize())
                    return {};
                return result;
            };
        }
        return factories;
    }
}
