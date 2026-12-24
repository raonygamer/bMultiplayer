#pragma once

#include <cstdint>

namespace multiplayer::campaign
{
    /// BKCO leaves seven action bits above the melee bit. A zero field keeps the original trigger
    /// behavior for older senders and for magazines larger than the field can represent.
    class Magazine
    {
    public:
        /// @param rounds Remaining rounds in the host's primary magazine.
        /// @return Bits to add to the action byte, with zero rounds distinct from an absent count.
        static constexpr std::uint8_t Encode(std::uint16_t rounds) noexcept
        {
            return rounds <= 126 ? static_cast<std::uint8_t>((rounds + 1) << 1) : 0;
        }

        /// @param actions Host action bits.
        /// @param trigger Native trigger for an uncounted weapon.
        /// @param rounds Local magazine, corrected on join, refill or a long interruption.
        /// @return Whether the local controller still owes the host a shot.
        bool Drive(std::uint8_t actions, bool trigger, std::uint16_t& rounds) noexcept
        {
            const auto count = static_cast<std::uint8_t>(actions >> 1);
            const auto last = previous;
            previous = count;
            if (!count)
                return trigger;
            const auto target = static_cast<std::uint16_t>(count - 1);
            // Let BLACK animate the reload of a genuinely empty clip. Never replay a burst
            // from before admission, or let an old held trigger empty the guest's magazine.
            if (!last || (rounds && (count > last || rounds < target)))
                rounds = target;
            if (rounds > target + 4)
                rounds = target + 1;
            return rounds > target;
        }

    private:
        std::uint8_t previous = 0; ///< Last encoded count, zero on a new spawn.
    };
}
