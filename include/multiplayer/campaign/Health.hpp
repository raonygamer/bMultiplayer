#pragma once

#include <multiplayer/Export.hpp>

#include <cstdint>

namespace multiplayer::campaign
{
    /// Server record for one guest. Only the server's mission attempt can reset an occupied seat.
    class MULTIPLAYER_API Health
    {
    public:
        /// @param participant Current connection identity, zero for a vacant seat.
        /// @param difficulty Native difficulty on the authority.
        /// @param down Whether the server has accepted a fall for this occupant.
        void Observe(std::uint32_t participant, unsigned difficulty, bool down) noexcept;

        /// @param damage Positive points from an authoritative hit.
        /// @return Whether this hit changed the player's health.
        bool Hurt(float damage) noexcept;

        /// @param small Whether the kit is consumed on contact.
        /// @return Whether the patient benefited from the kit.
        bool Treat(bool small) noexcept;

        /// @return Whether a carried kit can benefit this living player.
        bool Injured() const noexcept
        {
            return current > 0 && current < maximum;
        }

        /// @return Server budget remaining before a mandatory fall.
        float Remaining() const noexcept
        {
            return current;
        }

    private:
        std::uint32_t owner = 0; ///< Incarnation of the participant.
        float maximum = 0;       ///< Full health for this mission.
        float current = 0;       ///< Points after accepted hits and kit use.
        bool fallen = false;     ///< Requires server authorization before returning to play.
    };
}
