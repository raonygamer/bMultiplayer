#pragma once

#include <multiplayer/platform/ScreenSource.hpp>

namespace multiplayer::platform::windows
{
    /// Captures the system mix of a single playback endpoint chosen at share start.
    class Loopback final
    {
    public:
        /// @param sink Consented stream. No endpoint is touched for video-only requests.
        explicit Loopback(ScreenSource& sink);

        /// Stop capturing and release the endpoint on the creating thread.
        ~Loopback();

        /// Drain currently available frames without waiting. Endpoint loss ends audio only.
        void Pump() noexcept;

    private:
        /// WASAPI handles and the rate converter for an active playback device.
        struct Endpoint;
        std::unique_ptr<Endpoint> endpoint; ///< Absent on opt-out or device loss.
    };
}
