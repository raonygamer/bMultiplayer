#pragma once

#include <cstdint>

namespace multiplayer::protocol
{
    /// Item interactions are commands. Only the simulation can supply a balance or a world pose.
    enum class ItemAction : std::uint8_t
    {
        Take,    ///< Touch a mission object.
        Recover, ///< Touch a server-issued drop.
        Drop,    ///< Release one item from a personal inventory.
        Confirm, ///< Complete an outstanding grant.
        Cancel,  ///< Relinquish a reservation.
        Count,   ///< Exclusive bound.
    };

    /// Bound to one attempt, body and unit by the session. Receipts echo only the ticket.
    struct ItemInput
    {
        std::uint64_t Key = 0;               ///< Mission object or server drop ID on collection.
        std::uint32_t Attempt = 0;           ///< Current server mission.
        std::uint32_t Placement = 0;         ///< Spawn, revival or regroup generation.
        std::uint32_t Ticket = 0;            ///< Request number unique to the participant.
        std::uint8_t Unit = 0;               ///< Current streaming unit.
        ItemAction Verb = ItemAction::Count; ///< Requested interaction.
        std::uint8_t Category = 0;           ///< Health, ammunition, weapon or suppressor.
        std::uint8_t Variant = 0;            ///< Expected catalog entry, checked against the server.

        /// @return Whether this command only resolves an earlier reservation.
        constexpr bool Receipt() const noexcept
        {
            return Verb == ItemAction::Cancel || Verb == ItemAction::Confirm;
        }

        /// @return Whether the request can be resolved without a client-supplied outcome.
        constexpr bool Valid() const noexcept
        {
            if (!Attempt || !Placement || !Ticket || !Unit || Verb >= ItemAction::Count || Category > 4 || Category == 3)
                return false;
            if (Receipt())
                return !Key && !Category && !Variant;
            if (Verb == ItemAction::Drop)
                return !Key && (Category || !Variant);
            return Key != 0;
        }
    };

    static_assert(sizeof(ItemInput) == 24);
}
