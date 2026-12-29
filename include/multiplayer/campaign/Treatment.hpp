#pragma once

#include <multiplayer/API.hpp>
#include <multiplayer/Export.hpp>

#include <foundry/GPointer.hpp>
#include <foundry/HookGroup.hpp>
#include <foundry/game/CodeSite.hpp>

#include <array>
#include <cstdint>

namespace black
{
    struct Character;
}

namespace multiplayer::campaign
{
    class Armory;
    class Health;

    /// The server calls BLACK's kit routine on player-sized records in title memory.
    /// Each seat owns a record independent of its visible AI body and the host player.
    class MULTIPLAYER_API Treatment
    {
    public:
        /// Native refusal past the full-pouch message, also used while awaiting an item grant.
        static constexpr foundry::game::CodeSite RefuseKit = { { 0x001EA6C9 }, "32 C0 5E C3" };

        /// No title storage is needed until the first use of a kit.
        Treatment() = default;
        /// Releases title allocations after the last application.
        ~Treatment();
        /// The instruction hooks borrow this object's address.
        Treatment(const Treatment&) = delete;
        /// The title allocations have a single owner.
        Treatment& operator=(const Treatment&) = delete;

        /// @param hooks Active for the lifetime of the campaign.
        /// @return Whether the native pickup and treatment paths can be isolated.
        bool Install(foundry::HookGroup& hooks);

        /// @param slot Active human route.
        /// @param member Permanent identity of this seat's owner.
        /// @param points Authoritative health before a hit or treatment.
        /// @return A separate player-sized record in title memory, or null when unavailable.
        foundry::GPointer<black::Character> Player(std::uint8_t slot, std::uint32_t member, const Health& points);

        /// Tests a proposed pickup using the title's own admission rules before reserving it.
        /// @param slot Playing guest on the local server.
        /// @param member Current owner of the seat.
        /// @param points The server's current health balance.
        /// @param supplies The server's current inventory.
        /// @return Whether BLACK accepted exactly one carried kit on the supplied record.
        bool CanCarry(std::uint8_t slot, std::uint32_t member, const Health& points, const Armory& supplies);

        /// @param slot Playing guest on the local server.
        /// @param member Current owner of the seat, independent of its connection.
        /// @param points Server health account to credit after the title returns.
        /// @param supplies Server inventory to debit only for a successfully consumed carried kit.
        /// @param small Whether a world pickup supplies the treatment directly.
        /// @return Whether the treatment committed.
        bool Apply(std::uint8_t slot, std::uint32_t member, Health& points, Armory& supplies, bool small);

    private:
        /// @param slot Active server seat.
        /// @param member Current occupant.
        /// @param points Health to supply to BLACK.
        /// @param supplies Source of the actual number of kits in the pouch.
        /// @return Title record refreshed from the server's balances, or null for unavailable players.
        foundry::GPointer<black::Character> Prepare(std::uint8_t slot, std::uint32_t member, const Health& points, const Armory& supplies);

        /// One allocation per seat ever treated, reused across respawns.
        struct Record
        {
            foundry::GPointer<void> Storage; ///< Original allocation before aligning the player.
            std::uint32_t Owner = 0;         ///< Incarnation whose native record this is.
        };

        std::array<Record, Capacity> records = {}; ///< Bounded by simultaneous player capacity.
        std::uint32_t active = 0;                  ///< Patient of the synchronous call, zero outside treatment.
    };
}
