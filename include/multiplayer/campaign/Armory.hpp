#pragma once

#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/campaign/Shot.hpp>
#include <multiplayer/campaign/Stock.hpp>
#include <multiplayer/campaign/Transfer.hpp>

namespace multiplayer::campaign
{
    /// Mission supplies issued by the simulation. A guest cannot refill them by changing its load counter.
    class MULTIPLAYER_API Armory
    {
    public:
        /// @param options Effective rules selected by the server.
        explicit Armory(const RoomSettings& options) noexcept;
        /// @param network Current room and admitted participants.
        /// @param local Server's own mission generation and load state.
        void Update(const API& network, const Player& local) noexcept;

        /// @param slot Admitted guest receiving equipment.
        /// @param item Actual inventory gain.
        /// @param reserve Separate secondary fire count observed on the server.
        void Issue(std::uint8_t slot, Item item, std::uint32_t reserve = 0) noexcept;
        /// @param slot Admitted guest.
        /// @return Whether a new action can begin on this simulation step.
        bool Ready(std::uint8_t slot) const noexcept;
        /// @param slot Admitted guest.
        /// @param action Button resolved by the simulation.
        /// @param weapon Zero-based index in the server weapon table.
        /// @param suppressed Whether the primary shot requires an attachment.
        /// @return Whether inventory and the shared weapon clock accepted the action together.
        bool Use(std::uint8_t slot, protocol::Action action, unsigned weapon, bool suppressed = false) noexcept;

        /// @return Current server simulation time in milliseconds.
        std::uint64_t Time() const noexcept
        {
            return time;
        }

        /// @param slot Owner of the proposed stack.
        /// @param item Catalog-resolved inventory cost.
        /// @param commit Debit only when the drop becomes visible to the party.
        /// @return Whether the player has enough to cover this exchange.
        bool Deposit(std::uint8_t slot, Item item, bool commit) noexcept;
        /// @param parcel Native pickup or server-approved drop.
        /// @return Inventory cost or gain, absent for immediate-use health and unmapped items.
        static std::optional<Item> Contents(const Parcel& parcel) noexcept;

    private:
        /// @param slot Admitted guest firing.
        /// @param weapon Weapon definition index.
        /// @param suppressed Whether the shot requires an owned attachment.
        /// @return Whether the player can fire, charging one round for a counted shot.
        bool Fire(std::uint8_t slot, unsigned weapon, bool suppressed) noexcept;
        /// @param weapon Native weapon ID.
        /// @return The shared ammo pool, or Stock::NoPool for a missing definition.
        static unsigned Pool(unsigned weapon) noexcept;

        const RoomSettings& settings;                    ///< Rules select the countable categories.
        std::array<Stock, Capacity> held = {};           ///< Per-seat balances.
        std::array<std::uint32_t, Capacity> owners = {}; ///< Admitted participant identities.
        std::array<FireCadence, Capacity> clocks = {};   ///< One recovery per seat across attack types.
        std::uint64_t time = 0;                          ///< Pauses with the simulation.
        bool running = false;                            ///< Valid simulation clock and game state.
        Stock starting;                                  ///< Captured before host acquisitions.
        std::uint32_t host = 0;                          ///< Server incarnation.
        std::uint8_t load = 0;                           ///< Server attempt.
        bool issued = false;                             ///< Initial loadout captured.
    };
}
