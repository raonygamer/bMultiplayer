#include <multiplayer/platform/posix/Loopback.hpp>
#include <multiplayer/platform/posix/MediaLibrary.hpp>

#include <pipewire/extensions/metadata.h>
#include <pipewire/pipewire.h>
#include <spa/param/audio/format-utils.h>
#include <spa/utils/json.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>

namespace multiplayer::platform::posix
{
    namespace
    {
        /// Optional system monitor service on a connection separate from portal video.
        struct Playback
        {
            MediaLibrary Service = MediaLibrary("libpipewire-0.3.so.0");                                                                 ///< System PipeWire ABI.
            decltype(&pw_context_connect) Connect = Service.Bind<decltype(&pw_context_connect)>("pw_context_connect");                   ///< pw_context_connect entry point.
            decltype(&pw_core_disconnect) Disconnect = Service.Bind<decltype(&pw_core_disconnect)>("pw_core_disconnect");                ///< pw_core_disconnect entry point.
            decltype(&pw_proxy_destroy) DestroyProxy = Service.Bind<decltype(&pw_proxy_destroy)>("pw_proxy_destroy");                    ///< pw_proxy_destroy entry point.
            decltype(&pw_properties_new) Properties = Service.Bind<decltype(&pw_properties_new)>("pw_properties_new");                   ///< pw_properties_new entry point.
            decltype(&pw_stream_new) Stream = Service.Bind<decltype(&pw_stream_new)>("pw_stream_new");                                   ///< pw_stream_new entry point.
            decltype(&pw_stream_destroy) DestroyStream = Service.Bind<decltype(&pw_stream_destroy)>("pw_stream_destroy");                ///< pw_stream_destroy entry point.
            decltype(&pw_stream_add_listener) Listen = Service.Bind<decltype(&pw_stream_add_listener)>("pw_stream_add_listener");        ///< pw_stream_add_listener entry point.
            decltype(&pw_stream_connect) Start = Service.Bind<decltype(&pw_stream_connect)>("pw_stream_connect");                        ///< pw_stream_connect entry point.
            decltype(&pw_stream_dequeue_buffer) Dequeue = Service.Bind<decltype(&pw_stream_dequeue_buffer)>("pw_stream_dequeue_buffer"); ///< pw_stream_dequeue_buffer entry point.
            decltype(&pw_stream_queue_buffer) Return = Service.Bind<decltype(&pw_stream_queue_buffer)>("pw_stream_queue_buffer");        ///< pw_stream_queue_buffer entry point.
        };

        /// @return Immutable system service entry points.
        const Playback& API()
        {
            static const Playback Functions;
            return Functions;
        }

        /// An explicitly identified output. Names are only used to match the desktop default.
        struct Sink
        {
            std::uint32_t ID = PW_ID_ANY; ///< Object on this connection.
            char Name[512] = {};          ///< PipeWire node name for the default device.
            char Serial[32] = {};         ///< Monotonic target, safe against node ID reuse.
        };
    }

    /// A private playback connection opened only for a consented, watched share.
    struct Loopback::Monitor
    {
        /// @param owner Current consent.
        /// @param context Event loop of this viewer interval.
        Monitor(ScreenSource& owner, pw_context* context) :
            output(owner)
        {
            core = api.Connect(context, nullptr, 0);
            if (!core)
                return;
            registry = pw_core_get_registry(core, PW_VERSION_REGISTRY, 0);
            if (!registry)
                return;
            registryEvents.version = PW_VERSION_REGISTRY_EVENTS;
            registryEvents.global = Added;
            registryEvents.global_remove = Removed;
            pw_registry_add_listener(registry, &registryHook, &registryEvents, this);
        }

        /// Close the stream before its registry and core.
        ~Monitor()
        {
            if (stream)
                api.DestroyStream(stream);
            if (metadata)
                api.DestroyProxy(reinterpret_cast<pw_proxy*>(metadata));
            if (registry)
                api.DestroyProxy(reinterpret_cast<pw_proxy*>(registry));
            if (core)
                api.Disconnect(core);
            output.Audio({});
        }

        /// @param data Monitor receiving the registry updates.
        /// @param id New object ID.
        /// @param type Interface type.
        /// @param version Interface ABI version.
        /// @param properties Metadata service or audio node properties.
        static void Added(void* data, std::uint32_t id, std::uint32_t, const char* type, std::uint32_t version, const spa_dict* properties)
        {
            auto& self = *static_cast<Monitor*>(data);
            if (!properties)
                return;
            if (!self.metadata && spa_streq(type, PW_TYPE_INTERFACE_Metadata) && spa_streq(spa_dict_lookup(properties, PW_KEY_METADATA_NAME), "default"))
            {
                self.metadata = static_cast<pw_metadata*>(pw_registry_bind(self.registry, id, type, std::min(version, unsigned(PW_VERSION_METADATA)), 0));
                if (self.metadata)
                {
                    self.metadataEvents.version = PW_VERSION_METADATA_EVENTS;
                    self.metadataEvents.property = Default;
                    pw_metadata_add_listener(self.metadata, &self.metadataHook, &self.metadataEvents, data);
                }
                return;
            }
            if (!spa_streq(type, PW_TYPE_INTERFACE_Node) || !spa_streq(spa_dict_lookup(properties, PW_KEY_MEDIA_CLASS), "Audio/Sink"))
                return;
            const auto* name = spa_dict_lookup(properties, PW_KEY_NODE_NAME);
            const auto* serial = spa_dict_lookup(properties, PW_KEY_OBJECT_SERIAL);
            if (!name || !serial || !*serial)
                return;
            for (auto& sink : self.sinks)
            {
                if (sink.ID == PW_ID_ANY && std::strlen(name) < sizeof(sink.Name) && std::strlen(serial) < sizeof(sink.Serial))
                {
                    std::strcpy(sink.Name, name);
                    std::strcpy(sink.Serial, serial);
                    sink.ID = id;
                    break;
                }
            }
        }

        /// @param data Monitor receiving a disappearance.
        /// @param id Removed output, if any.
        static void Removed(void* data, std::uint32_t id)
        {
            auto& self = *static_cast<Monitor*>(data);
            for (auto& sink : self.sinks)
                if (sink.ID == id)
                    sink = {};
            if (self.selected == id)
                self.ended = true;
        }

        /// @param data Monitor receiving the system playback selection.
        /// @param subject Global metadata subject.
        /// @param key Property name.
        /// @param value JSON with the active sink's name.
        /// @return Success. Missing metadata leaves loopback disabled on multi-device systems.
        static int Default(void* data, std::uint32_t subject, const char* key, const char*, const char* value)
        {
            if (subject != PW_ID_CORE || !spa_streq(key, "default.audio.sink") || !value)
                return 0;
            auto& self = *static_cast<Monitor*>(data);
            spa_json root, object;
            spa_json_init(&root, value, std::strlen(value));
            if (spa_json_enter_object(&root, &object) <= 0)
                return 0;
            char field[128] = {};
            while (spa_json_get_string(&object, field, sizeof(field)) > 0)
            {
                char name[sizeof(self.preferred)] = {};
                if (spa_json_get_string(&object, name, sizeof(name)) <= 0)
                    break;
                if (spa_streq(field, "name"))
                {
                    std::strcpy(self.preferred, name);
                    break;
                }
            }
            return 0;
        }

        /// Match a default by name, or the sole sink if the server exposes no metadata service.
        void Update()
        {
            if (ended)
            {
                if (stream)
                {
                    api.DestroyStream(stream);
                    stream = nullptr;
                    output.Audio({});
                }
                return;
            }
            if (stream || !registry)
                return;
            const Sink* selectedSink = nullptr;
            for (const auto& sink : sinks)
            {
                if (sink.ID == PW_ID_ANY || (*preferred && !spa_streq(sink.Name, preferred)))
                    continue;
                if (selectedSink)
                    return;
                selectedSink = &sink;
            }
            if (!selectedSink || (!*preferred && std::chrono::steady_clock::now() < fallback))
                return;
            selected = selectedSink->ID;
            auto* properties = api.Properties(PW_KEY_MEDIA_TYPE, "Audio", PW_KEY_MEDIA_CATEGORY, "Capture", PW_KEY_MEDIA_ROLE, "Communication", PW_KEY_STREAM_CAPTURE_SINK, "true", PW_KEY_TARGET_OBJECT, selectedSink->Serial, "node.dont-fallback", "true", "node.dont-move", "true", PW_KEY_NODE_DONT_RECONNECT, "true", nullptr);
            if (!properties || !(stream = api.Stream(core, "bRunner playback", properties)))
            {
                ended = true;
                return;
            }
            streamEvents.version = PW_VERSION_STREAM_EVENTS;
            streamEvents.state_changed = State;
            streamEvents.process = Process;
            api.Listen(stream, &streamHook, &streamEvents, this);
            alignas(8) std::uint8_t storage[512] = {};
            spa_pod_builder builder;
            spa_pod_builder_init(&builder, storage, sizeof(storage));
            spa_audio_info_raw audio = {};
            audio.format = SPA_AUDIO_FORMAT_F32;
            audio.rate = 48000;
            audio.channels = 1;
            audio.position[0] = SPA_AUDIO_CHANNEL_MONO;
            const spa_pod* format = spa_format_audio_raw_build(&builder, SPA_PARAM_EnumFormat, &audio);
            constexpr auto Flags = static_cast<pw_stream_flags>(PW_STREAM_FLAG_AUTOCONNECT | PW_STREAM_FLAG_DONT_RECONNECT | PW_STREAM_FLAG_MAP_BUFFERS);
            if (!format || api.Start(stream, PW_DIRECTION_INPUT, PW_ID_ANY, Flags, &format, 1) < 0)
                ended = true;
        }

        /// @param data Current monitor.
        /// @param state New stream state. An unavailable monitor leaves the video running.
        static void State(void* data, pw_stream_state, pw_stream_state state, const char*)
        {
            if (state == PW_STREAM_STATE_ERROR || state == PW_STREAM_STATE_UNCONNECTED)
                static_cast<Monitor*>(data)->ended = true;
        }

        /// @param data Non-realtime monitor callback on the capture thread.
        static void Process(void* data)
        {
            auto& self = *static_cast<Monitor*>(data);
            while (auto* block = self.api.Dequeue(self.stream))
            {
                if (block->buffer && block->buffer->n_datas)
                {
                    const auto& plane = block->buffer->datas[0];
                    const auto* chunk = plane.chunk;
                    if (plane.data && chunk && !chunk->flags && chunk->offset <= plane.maxsize && chunk->size <= plane.maxsize - chunk->offset && !(chunk->offset % alignof(float)))
                    {
                        const auto* samples = static_cast<const float*>(plane.data) + chunk->offset / sizeof(float);
                        self.output.Audio({ samples, chunk->size / sizeof(float) });
                    }
                }
                self.api.Return(self.stream, block);
            }
        }

        ScreenSource& output;                                                                                               ///< Only receives samples for this captured surface.
        const Playback& api = API();                                                                                        ///< Link to optional PipeWire ABI.
        pw_core* core = nullptr;                                                                                            ///< Local playback connection.
        pw_registry* registry = nullptr;                                                                                    ///< Enumerates playback devices.
        pw_metadata* metadata = nullptr;                                                                                    ///< System-selected sink.
        pw_stream* stream = nullptr;                                                                                        ///< Monitor of the selected output only.
        pw_registry_events registryEvents = {};                                                                             ///< Device callbacks.
        pw_metadata_events metadataEvents = {};                                                                             ///< Default device callback.
        pw_stream_events streamEvents = {};                                                                                 ///< Sample callbacks.
        spa_hook registryHook = {};                                                                                         ///< Registry listener lifetime.
        spa_hook metadataHook = {};                                                                                         ///< Default output listener lifetime.
        spa_hook streamHook = {};                                                                                           ///< Audio listener lifetime.
        std::array<Sink, 64> sinks;                                                                                         ///< Bounded output discovery.
        char preferred[512] = {};                                                                                           ///< Exact default sink name.
        std::uint32_t selected = PW_ID_ANY;                                                                                 ///< Prevent reconnection to another device.
        std::chrono::steady_clock::time_point fallback = std::chrono::steady_clock::now() + std::chrono::milliseconds(500); ///< Allow asynchronous metadata discovery.
        bool ended = false;                                                                                                 ///< Never fall back to an input device.
    };

    bool Loopback::IsAvailable()
    {
        return API().Service.IsAvailable();
    }

    Loopback::Loopback(ScreenSource& owner, pw_context* context)
    {
        if (owner.WantsAudio() && IsAvailable())
            monitor = std::make_unique<Monitor>(owner, context);
    }

    Loopback::~Loopback() = default;

    void Loopback::Update()
    {
        if (monitor)
            monitor->Update();
    }
}
