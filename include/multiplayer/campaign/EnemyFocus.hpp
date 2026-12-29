#pragma once

#include <cstdint>

namespace multiplayer::campaign
{
    /// Adjusts only the player-specific terms of BLACK's native threat score.
    struct EnemyFocus
    {
        std::uint32_t Type; ///< Character type of the observing soldier.
        bool Partner;       ///< A human using a soldier body on the server.
        bool Challenged;    ///< The current target has another visible human competing for attention.

        /// @param native Score including sight, range, recent attacks and scripted orders.
        /// @return Equivalent human priority for the host and every guest.
        constexpr float Score(float native) const noexcept
        {
            // USA 0x19415D calls 0x185F10. Only the local player receives
            // the bonus. The sniper's separate table has no lock bonus.
            if (Type == 0x27)
                return native + (Partner ? 100.f : 0.f);
            if (Partner)
                native += 75.f;
            // The regular table at 0x289444 adds 50 at 0x19411C, equivalent
            // to 15 metres. Keep 1.5 metres to avoid swapping on every step.
            if (Challenged)
                native += 5.f - 50.f;
            return native;
        }
    };
}
