#pragma once

#include <array>
#include <cstdint>

namespace multiplayer::protocol
{
    /// Private reconciliation for one participant. Only the server may send this record.
    /// A definition's ammunition is distinct from every other gun, even within one pool.
    struct Equipment
    {
        static constexpr unsigned WeaponCount = 17;                       ///< Definition slots, including both launchers.
        static constexpr unsigned AmmoCount = 10;                         ///< BLACK reserve pools.
        static constexpr std::uint32_t Catalog = (1u << WeaponCount) - 1; ///< Valid definition bits.
        static constexpr std::uint8_t Reloading = 1;                      ///< Delay corrections until native insertion is over.
        static constexpr std::uint8_t Restored = 2;                       ///< Use this participant's checkpoint at spawn.
        static constexpr std::uint8_t Confirmed = 4;                      ///< Press includes zero on wrap.
        static constexpr std::uint8_t Saved = 8;                          ///< Checkpoint issue, kept apart from live corrections.
        static constexpr std::uint8_t Recovering = 16;                    ///< The previous weapon still owns the firing interval after a switch.
        std::uint32_t Attempt = 0;                                        ///< Session-unique server attempt.
        std::uint32_t Press = 0;                                          ///< Last resolved control serial.
        std::uint32_t Weapons = 0;                                        ///< Issued definitions.
        std::uint32_t Owned = 0;                                          ///< Available suppressors.
        std::uint32_t Fitted = 0;                                         ///< Equipped suppressors.
        std::array<std::uint16_t, WeaponCount> Loaded = {};               ///< Rounds travelling with each weapon.
        std::array<std::uint16_t, WeaponCount> Alternate = {};            ///< Secondary mode reserve.
        std::array<std::uint16_t, AmmoCount> Loose = {};                  ///< Unloaded rounds and grenades.
        std::uint8_t Host = 0;                                            ///< Load number of the matching host sample.
        std::uint8_t Selected = 0;                                        ///< Drawn definition plus one, or zero for none.
        std::uint8_t Packs = 0;                                           ///< Carried first aid.
        std::uint8_t Flags = 0;                                           ///< Reload and checkpoint state.

        /// @param other Previous state sent over this connection.
        /// @return Whether another reliable publication would be redundant.
        bool operator==(const Equipment& other) const noexcept = default;

        /// @return Whether every field can represent a valid server decision.
        constexpr bool Valid() const noexcept
        {
            if (!Attempt || ((Flags & Saved) && Flags != Saved) || ((Weapons | Owned) & ~Catalog) || (Fitted & ~(Weapons & Owned)) ||
                Selected > WeaponCount || (Selected && !(Weapons & (1u << (Selected - 1)))) ||
                Packs > 3 || ((Flags & Recovering) && !Selected) ||
                (Flags & ~(Reloading | Restored | Confirmed | Saved | Recovering)) || (Press && !(Flags & Confirmed)))
                return false;
            for (unsigned i = 0; i < WeaponCount; ++i)
                if (!(Weapons & (1u << i)) && (Loaded[i] || Alternate[i]))
                    return false;
            return true;
        }
    };

    static_assert(sizeof(Equipment) == 112);
}
