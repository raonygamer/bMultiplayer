#pragma once

#include <cstdint>

namespace multiplayer::protocol
{
    /// Discrete button edges that must survive a lost movement datagram.
    enum class Action : std::uint8_t
    {
        Fire,      ///< Primary trigger.
        Reload,    ///< Refill the current magazine.
        Throw,     ///< Throw a carried grenade.
        Launch,    ///< Fire a primary launcher.
        Secondary, ///< Use the under-barrel launcher.
        Strike,    ///< Close attack.
        Treat,     ///< Use a carried health pack.
        Count,     ///< Exclusive bound.
    };

    /// A press has no client clock, shot parameters, victim, damage or outcome.
    struct Press
    {
        std::uint32_t Attempt = 0;   ///< Confirmed mission instance.
        std::uint32_t Placement = 0; ///< Acknowledged spawn or regroup.
        std::uint8_t Unit = 0;       ///< Active server unit.
        Action Key = Action::Count;  ///< Requested action.
        std::uint8_t Weapon = 0;     ///< One-based equipped definition for weapon actions.
        std::uint8_t Reserved = 0;   ///< Zero.

        /// @return Whether the action and weapon fields form a canonical request.
        constexpr bool Valid() const noexcept
        {
            if (!Attempt || !Placement || !Unit || Key >= Action::Count || Reserved)
                return false;
            const bool armed = Key == Action::Fire || Key == Action::Reload || Key == Action::Launch || Key == Action::Secondary;
            return armed == (Weapon != 0);
        }
    };

    static_assert(sizeof(Press) == 12);

    struct Controls;
}
