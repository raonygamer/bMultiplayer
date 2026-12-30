#include <multiplayer/platform/posix/MediaLibrary.hpp>
#include <multiplayer/platform/posix/Portal.hpp>

#include <dbus/dbus.h>
#include <unistd.h>

#include <chrono>
#include <cstdlib>
#include <optional>
#include <string>
#include <utility>

namespace multiplayer::platform::posix
{
    namespace
    {
        /// Desktop service which owns the authorization UI.
        constexpr auto Desktop = "org.freedesktop.portal.Desktop";
        /// Desktop portal's root object.
        constexpr auto Root = "/org/freedesktop/portal/desktop";
        /// Screen capture interface, separate from remote desktop input permissions.
        constexpr auto ScreenCast = "org.freedesktop.portal.ScreenCast";
        /// Transient requests live until the picker responds.
        constexpr auto Request = "org.freedesktop.portal.Request";
        /// Authorization remains valid only while the session object exists.
        constexpr auto Grant = "org.freedesktop.portal.Session";

        /// Optional libdbus ABI. A missing library must not prevent watching other players.
        struct Bus
        {
            MediaLibrary Client = MediaLibrary("libdbus-1.so.3");                                                                                                                          ///< System bus client.
            decltype(&dbus_bus_get_private) Connect = Client.Bind<decltype(&dbus_bus_get_private)>("dbus_bus_get_private");                                                                ///< dbus_bus_get_private entry point.
            decltype(&dbus_bus_add_match) Subscribe = Client.Bind<decltype(&dbus_bus_add_match)>("dbus_bus_add_match");                                                                    ///< dbus_bus_add_match entry point.
            decltype(&dbus_connection_set_exit_on_disconnect) ExitOnDisconnect = Client.Bind<decltype(&dbus_connection_set_exit_on_disconnect)>("dbus_connection_set_exit_on_disconnect"); ///< dbus_connection_set_exit_on_disconnect entry point.
            decltype(&dbus_connection_close) Close = Client.Bind<decltype(&dbus_connection_close)>("dbus_connection_close");                                                               ///< dbus_connection_close entry point.
            decltype(&dbus_connection_unref) Release = Client.Bind<decltype(&dbus_connection_unref)>("dbus_connection_unref");                                                             ///< dbus_connection_unref entry point.
            decltype(&dbus_connection_read_write) Wait = Client.Bind<decltype(&dbus_connection_read_write)>("dbus_connection_read_write");                                                 ///< dbus_connection_read_write entry point.
            decltype(&dbus_connection_pop_message) Pop = Client.Bind<decltype(&dbus_connection_pop_message)>("dbus_connection_pop_message");                                               ///< dbus_connection_pop_message entry point.
            decltype(&dbus_connection_send_with_reply_and_block) Call = Client.Bind<decltype(&dbus_connection_send_with_reply_and_block)>("dbus_connection_send_with_reply_and_block");    ///< dbus_connection_send_with_reply_and_block entry point.
            decltype(&dbus_connection_send) Send = Client.Bind<decltype(&dbus_connection_send)>("dbus_connection_send");                                                                   ///< dbus_connection_send entry point.
            decltype(&dbus_connection_flush) Flush = Client.Bind<decltype(&dbus_connection_flush)>("dbus_connection_flush");                                                               ///< dbus_connection_flush entry point.
            decltype(&dbus_message_new_method_call) Method = Client.Bind<decltype(&dbus_message_new_method_call)>("dbus_message_new_method_call");                                         ///< dbus_message_new_method_call entry point.
            decltype(&dbus_message_unref) Free = Client.Bind<decltype(&dbus_message_unref)>("dbus_message_unref");                                                                         ///< dbus_message_unref entry point.
            decltype(&dbus_message_set_no_reply) NoReply = Client.Bind<decltype(&dbus_message_set_no_reply)>("dbus_message_set_no_reply");                                                 ///< dbus_message_set_no_reply entry point.
            decltype(&dbus_message_get_sender) Sender = Client.Bind<decltype(&dbus_message_get_sender)>("dbus_message_get_sender");                                                        ///< dbus_message_get_sender entry point.
            decltype(&dbus_message_has_sender) HasSender = Client.Bind<decltype(&dbus_message_has_sender)>("dbus_message_has_sender");                                                     ///< dbus_message_has_sender entry point.
            decltype(&dbus_message_has_path) HasPath = Client.Bind<decltype(&dbus_message_has_path)>("dbus_message_has_path");                                                             ///< dbus_message_has_path entry point.
            decltype(&dbus_message_is_signal) Signal = Client.Bind<decltype(&dbus_message_is_signal)>("dbus_message_is_signal");                                                           ///< dbus_message_is_signal entry point.
            decltype(&dbus_message_iter_init_append) Append = Client.Bind<decltype(&dbus_message_iter_init_append)>("dbus_message_iter_init_append");                                      ///< dbus_message_iter_init_append entry point.
            decltype(&dbus_message_iter_append_basic) Write = Client.Bind<decltype(&dbus_message_iter_append_basic)>("dbus_message_iter_append_basic");                                    ///< dbus_message_iter_append_basic entry point.
            decltype(&dbus_message_iter_open_container) Begin = Client.Bind<decltype(&dbus_message_iter_open_container)>("dbus_message_iter_open_container");                              ///< dbus_message_iter_open_container entry point.
            decltype(&dbus_message_iter_close_container) End = Client.Bind<decltype(&dbus_message_iter_close_container)>("dbus_message_iter_close_container");                             ///< dbus_message_iter_close_container entry point.
            decltype(&dbus_message_iter_init) Read = Client.Bind<decltype(&dbus_message_iter_init)>("dbus_message_iter_init");                                                             ///< dbus_message_iter_init entry point.
            decltype(&dbus_message_iter_get_arg_type) Type = Client.Bind<decltype(&dbus_message_iter_get_arg_type)>("dbus_message_iter_get_arg_type");                                     ///< dbus_message_iter_get_arg_type entry point.
            decltype(&dbus_message_iter_get_basic) Basic = Client.Bind<decltype(&dbus_message_iter_get_basic)>("dbus_message_iter_get_basic");                                             ///< dbus_message_iter_get_basic entry point.
            decltype(&dbus_message_iter_next) Next = Client.Bind<decltype(&dbus_message_iter_next)>("dbus_message_iter_next");                                                             ///< dbus_message_iter_next entry point.
            decltype(&dbus_message_iter_recurse) Recurse = Client.Bind<decltype(&dbus_message_iter_recurse)>("dbus_message_iter_recurse");                                                 ///< dbus_message_iter_recurse entry point.
        };

        /// @return Process-wide immutable entry points, resolved by the probe.
        const Bus& API()
        {
            static const Bus Service;
            return Service;
        }

        /// Reference to a private connection's D-Bus method call, response or signal.
        using Message = std::unique_ptr<DBusMessage, decltype(&dbus_message_unref)>;

        /// @param value Message produced by the system library, possibly absent.
        /// @return RAII reference.
        Message Own(DBusMessage* value)
        {
            return { value, API().Free };
        }

        /// @param iter Cursor over a compound response.
        /// @param type Expected basic D-Bus type.
        /// @param value Storage for the typed output.
        /// @return Whether the next item matched and was consumed.
        bool Take(DBusMessageIter& iter, int type, void* value)
        {
            if (API().Type(&iter) != type)
                return false;
            API().Basic(&iter, value);
            API().Next(&iter);
            return true;
        }

        /// @param parent Container at the current cursor.
        /// @param type Required container type.
        /// @param child Receives a cursor at the first item.
        /// @return Whether the container was present.
        bool Enter(DBusMessageIter& parent, int type, DBusMessageIter& child)
        {
            if (API().Type(&parent) != type)
                return false;
            API().Recurse(&parent, &child);
            return true;
        }

        /// @param array Portal property dictionary.
        /// @param name Exact option name.
        /// @param value Cursor into the unwrapped variant, borrowing the message.
        /// @return Whether the named property was found.
        bool Lookup(DBusMessageIter array, std::string_view name, DBusMessageIter& value)
        {
            DBusMessageIter pairs;
            if (!Enter(array, DBUS_TYPE_ARRAY, pairs))
                return false;
            do
            {
                const char* key = nullptr;
                DBusMessageIter pair;
                if (!Enter(pairs, DBUS_TYPE_DICT_ENTRY, pair) || !Take(pair, DBUS_TYPE_STRING, &key))
                    return false;
                if (name == key)
                    return Enter(pair, DBUS_TYPE_VARIANT, value);
            }
            while (API().Next(&pairs));
            return false;
        }

        /// @param options Current options dictionary.
        /// @param key ScreenCast option name.
        /// @param type Single basic D-Bus signature.
        /// @param value Pointer to the option value.
        /// @return Whether the dictionary entry was written.
        bool Add(DBusMessageIter& options, const char* key, const char* type, const void* value)
        {
            const auto& api = API();
            DBusMessageIter pair, variant;
            return api.Begin(&options, DBUS_TYPE_DICT_ENTRY, nullptr, &pair) && api.Write(&pair, DBUS_TYPE_STRING, &key) && api.Begin(&pair, DBUS_TYPE_VARIANT, type, &variant) && api.Write(&variant, *type, value) && api.End(&pair, &variant) && api.End(&options, &pair);
        }
    }

    /// A private D-Bus client lets the worker drain responses without a shared event loop.
    struct Portal::Session
    {
        /// Release unused resources even when the desktop portal fails mid-request.
        ~Session()
        {
            if (remote >= 0)
                close(remote);
            if (!connection)
                return;
            Close(request, Request);
            Close(grant, Grant);
            api.Flush(connection);
            api.Close(connection);
            api.Release(connection);
        }

        /// @param path A pending operation.
        /// @param interface Request or Session interface.
        void Close(const std::string& path, const char* interface)
        {
            if (path.empty() || sender.empty())
                return;
            auto call = Own(api.Method(sender.c_str(), path.c_str(), interface, "Close"));
            if (call)
            {
                api.NoReply(call.get(), true);
                api.Send(connection, call.get(), nullptr);
            }
        }

        /// @param call A synchronous worker-only call. User interaction comes later via Response.
        /// @return A reply from the same desktop service as previous requests, or null.
        Message Call(const Message& call)
        {
            auto result = Own(api.Call(connection, call.get(), 3000, nullptr));
            if (!result || !api.Sender(result.get()))
                return Own(nullptr);
            if (sender.empty())
                sender = api.Sender(result.get());
            if (!api.HasSender(result.get(), sender.c_str()))
                return Own(nullptr);
            return result;
        }

        /// @param name ScreenCast capability.
        /// @return A bit set, or zero when the interface is missing.
        std::uint32_t Flags(const char* name)
        {
            auto query = Own(api.Method(Desktop, Root, DBUS_INTERFACE_PROPERTIES, "Get"));
            if (!query)
                return 0;
            DBusMessageIter iter, value;
            api.Append(query.get(), &iter);
            if (!api.Write(&iter, DBUS_TYPE_STRING, &ScreenCast) || !api.Write(&iter, DBUS_TYPE_STRING, &name))
                return 0;
            auto reply = Call(query);
            std::uint32_t flags = 0;
            if (reply && api.Read(reply.get(), &iter) && Enter(iter, DBUS_TYPE_VARIANT, value))
                Take(value, DBUS_TYPE_UINT32, &flags);
            return flags;
        }

        /// @param source Owner of this request.
        /// @param method ScreenCast method to call.
        /// @return Async response containing the results dictionary, or null.
        Message Select(const ScreenSource& source, const char* method)
        {
            const std::string_view stage(method);
            const auto call = Own(api.Method(sender.c_str(), Root, ScreenCast, method));
            if (!call || source.IsCancelled())
                return Own(nullptr);
            DBusMessageIter iter, options;
            api.Append(call.get(), &iter);
            const auto* path = grant.c_str();
            const char* parent = "";
            if (!grant.empty() && !api.Write(&iter, DBUS_TYPE_OBJECT_PATH, &path))
                return Own(nullptr);
            if (stage == "Start" && !api.Write(&iter, DBUS_TYPE_STRING, &parent))
                return Own(nullptr);
            if (!api.Begin(&iter, DBUS_TYPE_ARRAY, "{sv}", &options) || !Add(options, "handle_token", "s", &method))
                return Own(nullptr);
            if (stage == "CreateSession" && !Add(options, "session_handle_token", "s", &method))
                return Own(nullptr);
            if (stage == "SelectSources")
            {
                if (!Add(options, "types", "u", &types))
                    return Own(nullptr);
                const std::uint32_t embedded = 2;
                if ((Flags("AvailableCursorModes") & embedded) && !Add(options, "cursor_mode", "u", &embedded))
                    return Own(nullptr);
            }
            if (!api.End(&iter, &options))
                return Own(nullptr);
            auto reply = Call(call);
            const char* pending = nullptr;
            if (!reply || !api.Read(reply.get(), &iter) || !Take(iter, DBUS_TYPE_OBJECT_PATH, &pending))
                return Own(nullptr);
            request = pending;
            while (!source.IsCancelled() && api.Wait(connection, 20))
            {
                while (auto message = Own(api.Pop(connection)))
                {
                    if (Closed(message))
                        return Own(nullptr);
                    if (!api.HasSender(message.get(), sender.c_str()) || !api.HasPath(message.get(), request.c_str()) || !api.Signal(message.get(), Request, "Response"))
                        continue;
                    request.clear();
                    std::uint32_t result = 0;
                    if (!api.Read(message.get(), &iter) || !Take(iter, DBUS_TYPE_UINT32, &result))
                        return Own(nullptr);
                    cancelled = result == 1;
                    return result == 0 ? std::move(message) : Own(nullptr);
                }
            }
            return Own(nullptr);
        }

        /// @param message Next private connection signal.
        /// @return Whether the portal has revoked the grant.
        bool Closed(const Message& message)
        {
            if (grant.empty() || !api.HasSender(message.get(), sender.c_str()) || !api.HasPath(message.get(), grant.c_str()) || !api.Signal(message.get(), Grant, "Closed"))
                return false;
            cancelled = true;
            grant.clear();
            return true;
        }

        /// @param source Lifetime of the pending user action.
        /// @return True when the user selected one application window or display.
        bool Authorize(const ScreenSource& source)
        {
            connection = api.Connect(DBUS_BUS_SESSION, nullptr);
            if (!connection)
                return false;
            api.ExitOnDisconnect(connection, false);
            api.Subscribe(connection, "type='signal',sender='org.freedesktop.portal.Desktop',interface='org.freedesktop.portal.Request',member='Response'", nullptr);
            api.Subscribe(connection, "type='signal',sender='org.freedesktop.portal.Desktop',interface='org.freedesktop.portal.Session',member='Closed'", nullptr);
            types = Flags("AvailableSourceTypes") & 3u;
            if (!types)
                return false;
            auto created = Select(source, "CreateSession");
            DBusMessageIter iter, value;
            const char* path = nullptr;
            if (!created || !api.Read(created.get(), &iter) || !api.Next(&iter) || !Lookup(iter, "session_handle", value))
                return false;
            if (!Take(value, DBUS_TYPE_STRING, &path) && !Take(value, DBUS_TYPE_OBJECT_PATH, &path))
                return false;
            grant = path;
            if (!Select(source, "SelectSources"))
                return false;
            auto started = Select(source, "Start");
            DBusMessageIter streams, entry, metadata;
            if (!started || !api.Read(started.get(), &iter) || !api.Next(&iter) || !Lookup(iter, "streams", value) ||
                !Enter(value, DBUS_TYPE_ARRAY, streams) || !Enter(streams, DBUS_TYPE_STRUCT, entry) || !Take(entry, DBUS_TYPE_UINT32, &node) ||
                api.Next(&streams) || node == UINT32_MAX)
                return false;
            if (Lookup(entry, "pipewire-serial", metadata))
                Take(metadata, DBUS_TYPE_UINT64, &serial);
            if (source.IsCancelled())
                return false;

            auto open = Own(api.Method(sender.c_str(), Root, ScreenCast, "OpenPipeWireRemote"));
            if (!open)
                return false;
            DBusMessageIter options;
            api.Append(open.get(), &iter);
            path = grant.c_str();
            if (!api.Write(&iter, DBUS_TYPE_OBJECT_PATH, &path) || !api.Begin(&iter, DBUS_TYPE_ARRAY, "{sv}", &options) || !api.End(&iter, &options))
                return false;
            auto reply = Call(open);
            return reply && api.Read(reply.get(), &iter) && Take(iter, DBUS_TYPE_UNIX_FD, &remote) && remote >= 0;
        }

        const Bus& api = API();               ///< Borrowed until the worker joins.
        DBusConnection* connection = nullptr; ///< Private session bus connection.
        std::string sender;                   ///< Unique name of the responding desktop service.
        std::string request;                  ///< Outstanding picker handle.
        std::string grant;                    ///< Nonpersistent ScreenCast session path.
        bool cancelled = false;               ///< User declined or revoked the request.
        int remote = -1;                      ///< PipeWire FD restricted by the portal.
        std::uint32_t types = 0;              ///< Supported window and monitor types.
        std::uint32_t node = UINT32_MAX;      ///< Selected node on a restricted remote.
        std::uint64_t serial = 0;             ///< Stable target on recent desktops.
    };

    Portal::Portal() :
        session(std::make_unique<Session>())
    {
    }

    Portal::~Portal() = default;

    bool Portal::IsAvailable()
    {
        return std::getenv("DBUS_SESSION_BUS_ADDRESS") && API().Client.IsAvailable();
    }

    ShareState Portal::Select(const ScreenSource& source)
    {
        if (IsAvailable() && session->Authorize(source))
            return ShareState::Live;
        return session->cancelled || source.IsCancelled() ? ShareState::Idle : ShareState::Failed;
    }

    bool Portal::IsActive()
    {
        const auto& api = session->api;
        if (session->grant.empty() || !api.Wait(session->connection, 0))
            return false;
        while (auto message = Own(api.Pop(session->connection)))
            if (session->Closed(message))
                return false;
        return true;
    }

    int Portal::TakeRemote() noexcept
    {
        return std::exchange(session->remote, -1);
    }

    std::uint64_t Portal::GetSerial() const noexcept
    {
        return session->serial;
    }

    std::uint32_t Portal::GetNode() const noexcept
    {
        return session->node;
    }
}
