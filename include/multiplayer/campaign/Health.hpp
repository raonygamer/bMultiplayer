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

        /// Commits a native treatment once, while its input and the server's balance still agree.
        /// @tparam Spend Server-side operation which consumes the kit or commits a world pickup.
        /// @param before Health supplied to BLACK.
        /// @param after Result from the server's native kit handler, including its hooks.
        /// @param spend Called only for an improvement within this player's health pool.
        /// @return Whether both the payment and health change succeeded.
        template <typename Spend>
        bool ApplyTreatment(float before, float after, Spend spend)
        {
            if (!Injured() || before != current || !(after > before && after <= maximum) || !spend())
                return false;
            current = after;
            return true;
        }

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
