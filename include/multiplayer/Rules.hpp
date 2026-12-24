#pragma once

#include <multiplayer/API.hpp>

#include <optional>

namespace multiplayer
{
    /// Choose an explicit value or inherit the campaign's reward.
    enum class RuleMode : std::uint8_t
    {
        Campaign, ///< Use the host's campaign rewards.
        Off,      ///< Disable this reward.
        On        ///< Enable this reward.
    };

    /// A room has one set of rules. Script objectives always belong to the whole squad.
    struct ServerRules
    {
        static constexpr std::uint32_t Channel = 0x454C5552;                       ///< RULE, a host value available before the mission.
        static constexpr std::uint8_t Weapons = 1;                                 ///< Dropped and placed weapons.
        static constexpr std::uint8_t Ammo = 2;                                    ///< Ammunition and grenades.
        static constexpr std::uint8_t Health = 4;                                  ///< Health and first aid kits.
        static constexpr std::uint8_t Attachments = 8;                             ///< Suppressors.
        static constexpr std::uint8_t All = Weapons | Ammo | Health | Attachments; ///< All physical pickups.

        RuleMode Infinite = RuleMode::Campaign; ///< Host override for all players.
        std::uint8_t Exclusive = All;           ///< Which kinds are removed for everyone on collection.

        RuleMode M16A2 = RuleMode::Campaign; ///< Starting weapon bonus on the next mission load.

        /// @param other Rules to compare.
        /// @return Whether every rule agrees.
        bool operator==(const ServerRules& other) const = default;

        /// @return Versioned wire value. No native layout or padding is transmitted.
        constexpr std::array<std::uint8_t, 4> Encode() const noexcept
        {
            return { 1, static_cast<std::uint8_t>(Infinite), Exclusive, static_cast<std::uint8_t>(M16A2) };
        }

        /// @param value Current RULE value from the host.
        /// @return Validated rules, empty for absent or unsupported versions.
        static constexpr std::optional<ServerRules> Decode(Bytes value) noexcept
        {
            if (value.size() != 4 || value[0] != 1 || value[1] > static_cast<std::uint8_t>(RuleMode::On) || (value[2] & ~All) || value[3] > static_cast<std::uint8_t>(RuleMode::On))
                return {};
            return ServerRules{ static_cast<RuleMode>(value[1]), value[2], static_cast<RuleMode>(value[3]) };
        }

        /// @return Explicit ammunition setting, or no override for the campaign.
        constexpr std::optional<bool> Unlimited() const noexcept
        {
            if (Infinite == RuleMode::Campaign)
                return {};
            return Infinite == RuleMode::On;
        }

        /// @param kind Native collision category, in dispatch order.
        /// @return Whether the server must choose a single recipient.
        constexpr bool IsExclusive(unsigned kind) const noexcept
        {
            constexpr std::array<std::uint8_t, 5> categories = { Health, Ammo, Weapons, 0, Attachments };
            return kind < categories.size() && (Exclusive & categories[kind]);
        }
    };
}
