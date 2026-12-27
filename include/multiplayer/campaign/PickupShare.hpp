#pragma once

#include <multiplayer/campaign/Transfer.hpp>

namespace multiplayer::campaign
{
    /// Server entitlement for one mission pickup or one AI drop. Personal
    /// portions belong to persistent room records, independent of routing.
    class MULTIPLAYER_API PickupShare
    {
    public:
        /// @param source Unclaimed contents and location observed by the server.
        explicit PickupShare(const Parcel& source) noexcept;

        /// @param player Server-issued identity and history index.
        /// @return The remaining contents. An empty magazine is a valid weapon.
        std::optional<Parcel> Portion(Member player) const noexcept;

        /// @param player Server-issued identity, including the host's reserved record.
        /// @param remaining Uncollected rounds in a loose ammo box, zero for a complete pickup.
        /// @return Whether the server reduced the participant's own portion.
        bool Consume(Member player, std::uint16_t remaining) noexcept;

        /// @param source Current authoritative location of a moving pickup.
        void Move(const Parcel& source) noexcept;

        /// @return Original contents and latest position even after the host collects.
        const Parcel& Source() const noexcept
        {
            return original;
        }

        /// The host has no guest seat or reconnect token.
        static constexpr Member Host = { 1, Member::Limit };

    private:
        Parcel original;                                           ///< Contents before any participant collected.
        std::array<std::uint32_t, Member::Limit + 1> members = {}; ///< Detect reuse of a departed player's history index.
        std::array<std::uint16_t, Member::Limit + 1> left = {};    ///< Personal partial ammunition balances.
    };
}
