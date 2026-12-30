#include <multiplayer/platform/posix/Loopback.hpp>
#include <multiplayer/platform/posix/MediaLibrary.hpp>
#include <multiplayer/platform/posix/Portal.hpp>
#include <multiplayer/platform/posix/VideoCodec.hpp>

#include <pipewire/pipewire.h>
#include <spa/param/video/format-utils.h>

#include <algorithm>
#include <chrono>
#include <optional>
#include <string>

namespace multiplayer::platform
{
    namespace
    {
        /// PipeWire calls resolved separately from the optional playback connection.
        struct PipeWire
        {
            posix::MediaLibrary Service = posix::MediaLibrary("libpipewire-0.3.so.0");                                                   ///< Media service ABI.
            decltype(&pw_init) Initialize = Service.Bind<decltype(&pw_init)>("pw_init");                                                 ///< pw_init entry point.
            decltype(&pw_deinit) Shutdown = Service.Bind<decltype(&pw_deinit)>("pw_deinit");                                             ///< pw_deinit entry point.
            decltype(&pw_loop_new) Loop = Service.Bind<decltype(&pw_loop_new)>("pw_loop_new");                                           ///< pw_loop_new entry point.
            decltype(&pw_loop_destroy) DestroyLoop = Service.Bind<decltype(&pw_loop_destroy)>("pw_loop_destroy");                        ///< pw_loop_destroy entry point.
            decltype(&pw_context_new) Context = Service.Bind<decltype(&pw_context_new)>("pw_context_new");                               ///< pw_context_new entry point.
            decltype(&pw_context_destroy) DestroyContext = Service.Bind<decltype(&pw_context_destroy)>("pw_context_destroy");            ///< pw_context_destroy entry point.
            decltype(&pw_context_connect_fd) Connect = Service.Bind<decltype(&pw_context_connect_fd)>("pw_context_connect_fd");          ///< pw_context_connect_fd entry point.
            decltype(&pw_core_disconnect) Disconnect = Service.Bind<decltype(&pw_core_disconnect)>("pw_core_disconnect");                ///< pw_core_disconnect entry point.
            decltype(&pw_properties_new) Properties = Service.Bind<decltype(&pw_properties_new)>("pw_properties_new");                   ///< pw_properties_new entry point.
            decltype(&pw_stream_new) Stream = Service.Bind<decltype(&pw_stream_new)>("pw_stream_new");                                   ///< pw_stream_new entry point.
            decltype(&pw_stream_destroy) DestroyStream = Service.Bind<decltype(&pw_stream_destroy)>("pw_stream_destroy");                ///< pw_stream_destroy entry point.
            decltype(&pw_stream_add_listener) Listen = Service.Bind<decltype(&pw_stream_add_listener)>("pw_stream_add_listener");        ///< pw_stream_add_listener entry point.
            decltype(&pw_stream_connect) Start = Service.Bind<decltype(&pw_stream_connect)>("pw_stream_connect");                        ///< pw_stream_connect entry point.
            decltype(&pw_stream_update_params) Update = Service.Bind<decltype(&pw_stream_update_params)>("pw_stream_update_params");     ///< pw_stream_update_params entry point.
            decltype(&pw_stream_dequeue_buffer) Dequeue = Service.Bind<decltype(&pw_stream_dequeue_buffer)>("pw_stream_dequeue_buffer"); ///< pw_stream_dequeue_buffer entry point.
            decltype(&pw_stream_queue_buffer) Return = Service.Bind<decltype(&pw_stream_queue_buffer)>("pw_stream_queue_buffer");        ///< pw_stream_queue_buffer entry point.
        };

        /// @return Process-wide immutable capture entry points.
        const PipeWire& API()
        {
            static const PipeWire Symbols;
            return Symbols;
        }

        /// Private main loop for the authorized remote. All callbacks run on this worker.
        class Connection final
        {
        public:
            /// @param grant Selected portal session. No unrestricted connection is opened for video.
            explicit Connection(posix::Portal& grant)
            {
                api.Initialize(nullptr, nullptr);
                loop = api.Loop(nullptr);
                if (!loop)
                    return;
                pw_loop_enter(loop);
                context = api.Context(loop, nullptr, 0);
                if (context)
                    core = api.Connect(context, grant.TakeRemote(), nullptr, 0);
            }

            /// Disconnect and release the restricted remote after all streams have closed.
            ~Connection()
            {
                if (core)
                    api.Disconnect(core);
                if (context)
                    api.DestroyContext(context);
                if (loop)
                {
                    pw_loop_leave(loop);
                    api.DestroyLoop(loop);
                }
                api.Shutdown();
            }

            /// @return Restricted video connection, null when initialization failed.
            pw_core* GetCore() const noexcept
            {
                return core;
            }

            /// @return Context for a separately authorized playback connection.
            pw_context* GetContext() const noexcept
            {
                return context;
            }

            /// @param timeout Maximum milliseconds before rechecking viewer demand and revocation.
            /// @return True while the event loop is available.
            bool Dispatch(int timeout)
            {
                const auto result = pw_loop_iterate(loop, timeout);
                return result >= 0 || result == -EINTR;
            }

        private:
            const PipeWire& api = API();   ///< System ABI.
            pw_loop* loop = nullptr;       ///< Capture thread event loop.
            pw_context* context = nullptr; ///< Shared dispatch of separate connections.
            pw_core* core = nullptr;       ///< One selected surface on a restricted remote.
        };

        /// Encoding follows wall time, including when the guest simulation is paused.
        using Clock = std::chrono::steady_clock;

        /// One watched interval. No stream, hardware frames or encoder survive the last viewer.
        class Desktop final
        {
        public:
            /// @param owner Authorized source and bounded transport queues.
            explicit Desktop(ScreenSource& owner) :
                output(owner),
                quality(owner.GetQuality())
            {
            }

            /// Release the PipeWire stream before the restricted core.
            ~Desktop()
            {
                if (stream)
                    api.DestroyStream(stream);
            }

            /// @param core Restricted portal connection.
            /// @param grant Selected stable serial or legacy node.
            /// @return Whether source negotiation started.
            bool Start(pw_core* core, const posix::Portal& grant)
            {
                encoder = posix::VideoEncoder::Open(quality);
                if (!encoder)
                    return false;
                output.SetEncoder(encoder->GetName());
                const auto serial = std::to_string(grant.GetSerial());
                auto* properties = api.Properties(PW_KEY_MEDIA_TYPE, "Video", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Screen", PW_KEY_NODE_DONT_RECONNECT, "true", "node.dont-fallback", "true", "node.dont-move", "true", grant.GetSerial() ? PW_KEY_TARGET_OBJECT : nullptr, serial.c_str(), nullptr);
                if (!properties || !(stream = api.Stream(core, "bRunner screen", properties)))
                    return false;
                events.version = PW_VERSION_STREAM_EVENTS;
                events.state_changed = State;
                events.param_changed = Format;
                events.process = Pending;
                api.Listen(stream, &hook, &events, this);

                alignas(8) std::uint8_t storage[1024] = {};
                spa_pod_builder builder;
                spa_pod_builder_init(&builder, storage, sizeof(storage));
                const spa_rectangle canvas = { static_cast<unsigned>(quality.Width), static_cast<unsigned>(quality.Height) };
                const spa_rectangle minimum = { 1, 1 };
                const spa_rectangle maximum = { 16384, 16384 };
                const spa_fraction target = { static_cast<unsigned>(quality.Rate), 1 };
                const spa_fraction low = { 0, 1 };
                const spa_fraction high = { 1000, 1 };
                const auto* raw = static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder, SPA_TYPE_OBJECT_Format, SPA_PARAM_EnumFormat, SPA_FORMAT_mediaType, SPA_POD_Id(SPA_MEDIA_TYPE_video), SPA_FORMAT_mediaSubtype, SPA_POD_Id(SPA_MEDIA_SUBTYPE_raw), SPA_FORMAT_VIDEO_format, SPA_POD_CHOICE_ENUM_Id(5, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRx, SPA_VIDEO_FORMAT_BGRA, SPA_VIDEO_FORMAT_RGBx, SPA_VIDEO_FORMAT_RGBA), SPA_FORMAT_VIDEO_size, SPA_POD_CHOICE_RANGE_Rectangle(&canvas, &minimum, &maximum), SPA_FORMAT_VIDEO_framerate, SPA_POD_CHOICE_RANGE_Fraction(&target, &low, &high)));
                constexpr auto Flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_DONT_RECONNECT | PW_STREAM_FLAG_MAP_BUFFERS);
                const auto node = grant.GetSerial() ? PW_ID_ANY : grant.GetNode();
                return raw && api.Start(stream, PW_DIRECTION_INPUT, node, Flags, &raw, 1) >= 0;
            }

            /// @return Milliseconds to the next deadline. While idle, wake only for a new frame or subscriber.
            int Timeout() const
            {
                if (!pending)
                    return 20;
                const auto remaining = std::chrono::ceil<std::chrono::milliseconds>(next - Clock::now()).count();
                return static_cast<int>(std::clamp<std::int64_t>(remaining, 0, 20));
            }

            /// Consume the newest complete frame, or refresh a static screen for a new subscriber.
            /// @return False on disconnect, failed negotiation or codec failure.
            bool Update()
            {
                const auto now = Clock::now();
                if (ended || (!started && now - opened > std::chrono::seconds(12)))
                    return false;
                if (now < next)
                    return true;

                pw_buffer* buffer = nullptr;
                if (pending)
                {
                    pending = false;
                    while (auto* newer = api.Dequeue(stream))
                    {
                        if (buffer)
                            api.Return(stream, buffer);
                        buffer = newer;
                    }
                }
                auto frame = GetSurface(buffer);
                const auto key = output.TakeKeyframe() || now >= refresh;
                if (!frame && !buffered && (!started || !key))
                {
                    if (buffer)
                        api.Return(stream, buffer);
                    return true;
                }

                bool independent = false;
                const bool encoded = encoder->Encode(frame ? &*frame : nullptr, key, packet, independent);
                if (buffer)
                    api.Return(stream, buffer);
                if (!encoded)
                    return false;
                output.SetEncoder(encoder->GetName());
                const auto period = std::chrono::nanoseconds(1000000000 / quality.Rate);
                next = std::max(next + period, now + period * 3 / 4);
                buffered = packet.empty();
                if (buffered)
                    return true;
                if (independent)
                    refresh = now + std::chrono::seconds(2);
                started = true;
                return output.Video(packet, independent);
            }

        private:
            /// @param data Current watched interval.
            /// @param state Stream status from the portal connection.
            static void State(void* data, pw_stream_state, pw_stream_state state, const char*)
            {
                auto& self = *static_cast<Desktop*>(data);
                if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED)
                    self.ended = true;
            }

            /// @param data Current watched interval.
            /// @param id Negotiated parameter identifier.
            /// @param value Raw format for the current surface size.
            static void Format(void* data, std::uint32_t id, const spa_pod* value)
            {
                auto& self = *static_cast<Desktop*>(data);
                if (id != SPA_PARAM_Format || !value)
                    return;
                self.format = {};
                if (spa_format_video_raw_parse(value, &self.format) < 0)
                {
                    self.ended = true;
                    return;
                }
                alignas(8) std::uint8_t storage[512] = {};
                spa_pod_builder builder;
                spa_pod_builder_init(&builder, storage, sizeof(storage));
                const spa_pod* params[] = {
                    static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder, SPA_TYPE_OBJECT_ParamBuffers, SPA_PARAM_Buffers, SPA_PARAM_BUFFERS_dataType, SPA_POD_CHOICE_FLAGS_Int((1 << SPA_DATA_MemFd) | (1 << SPA_DATA_MemPtr)))),
                    static_cast<const spa_pod*>(spa_pod_builder_add_object(&builder, SPA_TYPE_OBJECT_ParamMeta, SPA_PARAM_Meta, SPA_PARAM_META_type, SPA_POD_Id(SPA_META_VideoCrop), SPA_PARAM_META_size, SPA_POD_Int(sizeof(spa_meta_region))))
                };
                if (!params[0] || !params[1] || self.api.Update(self.stream, params, 2) < 0)
                    self.ended = true;
            }

            /// @param data Defer conversion and encoding until the next negotiated deadline.
            static void Pending(void* data)
            {
                static_cast<Desktop*>(data)->pending = true;
            }

            /// @param buffer Latest mapped frame. Lifetime ends on returning it to the server.
            /// @return Validated desktop crop with no bytes outside the selected rectangle.
            std::optional<posix::Surface> GetSurface(pw_buffer* buffer) const
            {
                if (!buffer || !buffer->buffer || buffer->buffer->n_datas != 1)
                    return {};
                const auto& plane = buffer->buffer->datas[0];
                const auto* chunk = plane.chunk;
                if (!plane.data || !chunk || chunk->flags || !chunk->size || chunk->offset > plane.maxsize || chunk->size > plane.maxsize - chunk->offset)
                    return {};
                const auto* header = static_cast<const spa_meta_header*>(spa_buffer_find_meta_data(buffer->buffer, SPA_META_Header, sizeof(spa_meta_header)));
                if (header && (header->flags & SPA_META_HEADER_FLAG_CORRUPTED))
                    return {};
                const auto* crop = static_cast<const spa_meta_region*>(spa_buffer_find_meta_data(buffer->buffer, SPA_META_VideoCrop, sizeof(spa_meta_region)));
                const auto size = format.size;
                if (!size.width || size.width > 16384 || !size.height || size.height > 16384)
                    return {};
                const auto stride = chunk->stride ? chunk->stride : static_cast<int>(size.width * 4);
                if (stride < static_cast<int>(size.width * 4) || static_cast<std::uint64_t>(stride) * (size.height - 1) + size.width * 4 > chunk->size)
                    return {};
                const auto* pixels = static_cast<const std::uint8_t*>(plane.data) + chunk->offset;
                auto width = size.width;
                auto height = size.height;
                if (crop && spa_meta_region_is_valid(crop))
                {
                    const auto origin = crop->region.position;
                    width = crop->region.size.width;
                    height = crop->region.size.height;
                    if (origin.x < 0 || origin.y < 0 || width > size.width || height > size.height || static_cast<unsigned>(origin.x) > size.width - width || static_cast<unsigned>(origin.y) > size.height - height)
                        return {};
                    pixels += static_cast<std::size_t>(origin.y) * stride + origin.x * 4;
                }
                const bool blue = format.format == SPA_VIDEO_FORMAT_BGRA || format.format == SPA_VIDEO_FORMAT_BGRx;
                if (!blue && format.format != SPA_VIDEO_FORMAT_RGBA && format.format != SPA_VIDEO_FORMAT_RGBx)
                    return {};
                return posix::Surface{ pixels, static_cast<int>(width), static_cast<int>(height), stride, blue };
            }

            const PipeWire& api = API();                  ///< Dynamic system entry points.
            ScreenSource& output;                         ///< Destination of compressed pictures.
            const ShareQuality quality;                   ///< Stable for one projection.
            std::unique_ptr<posix::VideoEncoder> encoder; ///< Hardware or low-delay software backend.
            pw_stream* stream = nullptr;                  ///< Bound to the granted node only.
            pw_stream_events events = {};                 ///< Stable callback storage.
            spa_hook hook = {};                           ///< Listener lifetime.
            spa_video_info_raw format = {};               ///< Latest negotiated source format.
            Clock::time_point opened = Clock::now();      ///< Bound failed negotiations.
            Clock::time_point next = {};                  ///< Earliest time to consume a new sample.
            Clock::time_point refresh = {};               ///< Keyframe deadline for a static desktop.
            std::vector<std::byte> packet;                ///< Recycled encoder output.
            bool pending = false;                         ///< Buffer ready for downscaling at the next deadline.
            bool buffered = false;                        ///< Complete delayed output even when the selected window is motionless.
            bool started = false;                         ///< At least one picture has been delivered.
            bool ended = false;                           ///< Terminal disconnect or unsupported pixel format.
        };
    }

    ScreenFeatures ScreenSource::Probe()
    {
        auto features = posix::VideoEncoder::Probe();
        features.Capture = features.Capture && posix::Portal::IsAvailable() && API().Service.IsAvailable();
        if (features.Capture && posix::Loopback::IsAvailable())
            features.Audio = ShareAudio::System;
        return features;
    }

    ShareState ScreenSource::Run()
    {
        posix::Portal portal;
        const auto result = portal.Select(*this);
        if (result != ShareState::Live || IsCancelled())
            return result;
        SetLive();
        Connection connection(portal);
        if (!connection.GetCore())
            return ShareState::Failed;
        std::unique_ptr<Desktop> screen;
        std::unique_ptr<posix::Loopback> monitor;
        while (!IsCancelled() && portal.IsActive())
        {
            if (HasAudioAudience())
            {
                if (!monitor)
                    monitor = std::make_unique<posix::Loopback>(*this, connection.GetContext());
                monitor->Update();
            }
            else
                monitor.reset();
            if (HasAudience())
            {
                if (!screen)
                {
                    screen = std::make_unique<Desktop>(*this);
                    if (!screen->Start(connection.GetCore(), portal))
                        return ShareState::Failed;
                }
                if (!screen->Update())
                    return portal.IsActive() ? ShareState::Failed : ShareState::Idle;
            }
            else
                screen.reset();
            if (!connection.Dispatch(screen ? screen->Timeout() : 40))
                return ShareState::Failed;
        }
        return ShareState::Idle;
    }
}
