#pragma once

#include <multiplayer/platform/ScreenSource.hpp>

struct pw_context;

namespace multiplayer::platform::posix
{
    /// Optional monitoring of an identified playback sink. Never resolve a default microphone.
    class Loopback final
    {
    public:
        /// @return Whether the optional playback API resolved.
        static bool IsAvailable();
        /// @param owner Authorized share.
        /// @param context PipeWire event loop for the active viewer interval.
        Loopback(ScreenSource& owner, pw_context* context);
        /// Release all capture buffers before the associated event loop exits.
        ~Loopback();
        /// Open only after discovering the default playback sink by name and serial.
        void Update();

    private:
        /// Private source registry and monitor stream.
        struct Monitor;
        std::unique_ptr<Monitor> monitor; ///< Null when playback was not authorized.
    };
}
