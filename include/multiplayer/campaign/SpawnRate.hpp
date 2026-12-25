#pragma once

#include <multiplayer/Rules.hpp>
#include <multiplayer/campaign/Loadouts.hpp>

#include <bit>

namespace multiplayer::campaign
{
    /// Distributes fractional multipliers across successful campaign spawns.
    class SpawnRate
    {
    public:
        /// @param steps Enemy count in quarters.
        /// @param required Whether the original actor must remain for a script.
        /// @return Total number of actors to make, including the original.
        constexpr unsigned Take(std::uint8_t steps, bool required) noexcept
        {
            if (steps != scale)
            {
                scale = steps;
                remainder = steps < ServerRules::Unit ? ServerRules::Unit - 1 : 0;
            }
            if (required && steps < ServerRules::Unit)
                return 1;
            const unsigned total = remainder + steps;
            remainder = total % ServerRules::Unit;
            return total / ServerRules::Unit;
        }

    private:
        std::uint8_t scale = 0;     ///< Start a fresh sequence after a rule change.
        std::uint8_t remainder = 0; ///< Credit for the next eligible point.
    };

    /// @param key Published actor identity.
    /// @return Whether this is a server-created enemy with no mission links.
    constexpr bool IsReinforcement(Identity key) noexcept
    {
        return (key[1] & 0xFFFFFF00u) == 0x00C00E00u;
    }

    /// @param source Mission spawn identity shared across peers, independent of load order.
    /// @param serial Separates successive actors from the same point.
    /// @return Actor key with a reserved high word and a fingerprint of the point.
    constexpr Identity ReinforcementKey(Identity source, std::uint8_t serial) noexcept
    {
        return { std::rotl(source[0], 13) ^ (source[1] * 0x9E3779B1u), 0x00C00E00u | serial };
    }
}
