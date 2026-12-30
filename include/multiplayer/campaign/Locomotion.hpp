#pragma once

#include <multiplayer/protocol/Control.hpp>

namespace multiplayer::campaign
{
    /// Server-owned stick response for one player, in the player's local axes.
    class MULTIPLAYER_API Locomotion
    {
    public:
        /// Input to BLACK's character solver, before contacts and gravity.
        struct Step
        {
            Vector Direction = {}; ///< Unit horizontal world direction, or zero at rest.
            float Speed = 0;       ///< Metres per second.
        };

        /// @param pad Bounded inputs sampled for this server tick.
        /// @param frames Elapsed retail steps, including the fractional part, on the server.
        /// @param ceiling Speed ceiling requested by the server in metres per second.
        /// @return Desired horizontal motion for this tick.
        Step Advance(const protocol::Controls& pad, float frames, float ceiling = 4.5f) noexcept;

    private:
        float strafe = 0;  ///< Lateral velocity before applying the current yaw.
        float forward = 0; ///< Longitudinal velocity before applying the current yaw.
    };
}
