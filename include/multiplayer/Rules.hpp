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

        static constexpr std::uint8_t Unit = 4;                   ///< Multipliers are measured in quarter steps.
        static constexpr std::uint8_t Maximum = 4 * Unit;         ///< Largest health or damage multiplier.
        static constexpr std::uint8_t PopulationLimit = 3 * Unit; ///< At most two extra waves.

        static constexpr std::uint16_t DefaultRegroup = 1000;  ///< Default hold or menu delay in milliseconds.
        static constexpr std::uint16_t MaximumRegroup = 60000; ///< Longest permitted wait.
        static constexpr std::uint16_t NoRegroup = 0xFFFF;     ///< Server has disabled regroup entirely.
        static constexpr std::uint8_t FullHealth = 100;        ///< Default percentage restored on revival.

        RuleMode Infinite = RuleMode::Campaign; ///< Host override for all players.
        std::uint8_t Exclusive = All;           ///< Which kinds are removed for everyone on collection.

        RuleMode M16A2 = RuleMode::Campaign; ///< Starting weapon bonus on the next mission load.

        std::uint8_t EnemyDamage = Unit; ///< Enemy attacks against players.
        std::uint8_t EnemyHealth = Unit; ///< Health of newly spawned hostiles.
        std::uint8_t EnemyCount = Unit;  ///< Enemy wave multiplier in quarters.
        bool FriendlyFire = false;       ///< Allow one player to harm another.

        std::uint16_t RegroupDelay = DefaultRegroup; ///< Server time required before choosing a landing.
        std::uint8_t RespawnHealth = FullHealth;     ///< Percent of maximum HP after a rescue or checkpoint revival.

        /// @param steps Multiplier in quarter steps.
        /// @return Scale to apply to the native value.
        static constexpr float Scale(std::uint8_t steps) noexcept
        {
            return static_cast<float>(steps) / Unit;
        }

        /// @param other Rules to compare.
        /// @return Whether every rule agrees.
        bool operator==(const ServerRules& other) const = default;

        /// @return Versioned wire value. No native layout or padding is transmitted.
        constexpr std::array<std::uint8_t, 11> Encode() const noexcept
        {
            return { 4, static_cast<std::uint8_t>(Infinite), Exclusive, static_cast<std::uint8_t>(M16A2), EnemyDamage, EnemyHealth, EnemyCount, static_cast<std::uint8_t>(FriendlyFire), static_cast<std::uint8_t>(RegroupDelay), static_cast<std::uint8_t>(RegroupDelay >> 8), RespawnHealth };
        }

        /// @param value Current RULE value from the host.
        /// @return Validated rules, empty for absent or unsupported versions.
        static constexpr std::optional<ServerRules> Decode(Bytes value) noexcept
        {
            constexpr std::array<std::size_t, 5> Sizes = { 0, 4, 8, 10, 11 };
            if (value.empty() || value[0] >= Sizes.size() || value.size() != Sizes[value[0]])
                return {};
            if (value[1] > static_cast<std::uint8_t>(RuleMode::On) || (value[2] & ~All) || value[3] > static_cast<std::uint8_t>(RuleMode::On))
                return {};
            ServerRules rules = { static_cast<RuleMode>(value[1]), value[2], static_cast<RuleMode>(value[3]) };
            if (value[0] == 1)
                return rules;
            if (!value[4] || value[4] > Maximum || !value[5] || value[5] > Maximum || !value[6] || value[6] > PopulationLimit || value[7] > 1)
                return {};
            rules.EnemyDamage = value[4];
            rules.EnemyHealth = value[5];
            rules.EnemyCount = value[6];
            rules.FriendlyFire = value[7] != 0;
            if (value[0] >= 3)
            {
                rules.RegroupDelay = static_cast<std::uint16_t>(value[8] | (value[9] << 8));
                if (rules.RegroupDelay != NoRegroup && rules.RegroupDelay > MaximumRegroup)
                    return {};
            }
            if (value[0] >= 4)
            {
                if (!value[10] || value[10] > FullHealth)
                    return {};
                rules.RespawnHealth = value[10];
            }
            return rules;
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
            constexpr std::array<std::uint8_t, 5> Categories = { Health, Ammo, Weapons, 0, Attachments };
            return kind < Categories.size() && (Exclusive & Categories[kind]);
        }
    };
}
