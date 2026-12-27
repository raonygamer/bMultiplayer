#pragma once

#include <multiplayer/protocol/Control.hpp>

namespace multiplayer::campaign
{
    /// Movement derived from stick input for BLACK's character solver.
    struct MULTIPLAYER_API Locomotion
    {
        Vector Direction = {}; ///< Horizontal world direction, independently normalized.
        float Speed = 0;       ///< Requested metres per second, before collision.

        /// @param pad Bounded inputs sampled for this server tick.
        /// @return Desired horizontal motion. Gravity and elapsed time belong to the native solver.
        static Locomotion Plan(const protocol::Controls& pad) noexcept;
    };
}
