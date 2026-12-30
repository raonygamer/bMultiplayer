#pragma once

#include <multiplayer/campaign/Reload.hpp>
#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/campaign/Shot.hpp>
#include <multiplayer/campaign/Stock.hpp>
#include <multiplayer/campaign/Transfer.hpp>
#include <multiplayer/protocol/Equipment.hpp>

#include <foundry/HookGroup.hpp>

namespace black
{
    struct Character;
    struct Loadout;
}

namespace multiplayer::session
{
    class Session;
}

namespace multiplayer::campaign
{
    class WeaponLibrary;

    /// Mission supplies issued by the simulation. A guest cannot refill them by changing its load counter.
    class MULTIPLAYER_API Armory
    {
    public:
        /// @param options Effective rules selected by the server.
        /// @param actions Shared native timing data, owned by the actor system.
        Armory(const RoomSettings& options, const WeaponLibrary& actions) noexcept;
        /// @param hooks Startup bindings that observe mission issue and checkpoints.
        /// @param network Connection owning any restored inventory.
        /// @return Whether the native inventory boundaries are available.
        bool Install(foundry::HookGroup& hooks, session::Session& network);
        /// @param network Current room and admitted participants.
        /// @param local Server's own mission generation and load state.
        void Update(const API& network, const Player& local) noexcept;

        /// @param network Private transport for equipment confirmations.
        /// @param local This machine's current player.
        /// @param transferring Whether a local pickup or drop is awaiting its server receipt.
        void Synchronize(session::Session& network, const Player& local, bool transferring);

        /// @param slot Seat assigned by the server.
        /// @return Current authoritative inventory, or null outside this mission.
        const Stock* Balance(std::uint8_t slot) const noexcept;

        /// @param slot Seat assigned by the server.
        /// @param weapon Requested definition, zero based.
        /// @return Whether the player may draw this weapon.
        bool Select(std::uint8_t slot, std::uint8_t weapon) noexcept;
        /// @param slot Seat assigned by the server.
        /// @param request Begin a manual reload on this frame.
        /// @param interrupt Request interruption of a per-round action.
        /// @return Whether the server is reloading this weapon.
        bool HandleReload(std::uint8_t slot, bool request, bool interrupt) noexcept;

        /// @param slot Admitted guest receiving equipment from the simulation.
        /// @param item Exact inventory gain after all capacity checks.
        /// @param reserve Separate secondary fire count.
        /// @return Whether the item was added.
        bool Issue(std::uint8_t slot, Item item, std::uint32_t reserve = 0) noexcept;
        /// @param slot Owner releasing a stack.
        /// @param parcel Proposed drop without a quantity.
        /// @return The canonical stack that may leave this player's equipment.
        std::optional<Item> Offer(std::uint8_t slot, const Parcel& parcel) const noexcept;
        /// @param slot Participant standing at the pickup.
        /// @param parcel Contents of a server pickup.
        /// @return Bounded exchange for the current mission and weapon selection.
        std::optional<Collection> Plan(std::uint8_t slot, const Parcel& parcel) const noexcept;
        /// @param slot Participant accepting the offer.
        /// @param parcel Server pickup still reserved by this participant.
        /// @param plan Original terms of the transfer.
        /// @param secondary Secondary ammunition held by a dropped weapon.
        /// @return Whether the entire grant and any required replacement succeeded.
        bool Collect(std::uint8_t slot, const Parcel& parcel, const Collection& plan, std::uint32_t secondary) noexcept;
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
        /// @param slot Equipped participant.
        /// @param shotInterval Firing interval for an embedded reload, absent for a standalone reload.
        void StartReload(std::uint8_t slot, std::optional<float> shotInterval = {}) noexcept;

        /// @param issue Local BLACK checkpoint, before either weapon is loaded.
        /// @param state Individual server-authorized equipment.
        void Restore(black::Loadout& issue, const protocol::Equipment& state) noexcept;
        /// @param actor Native player after BLACK assembled its two weapons.
        /// @note Additional slots are supplied by the active inventory. Their capacity is never set here.
        void FinishRestore(black::Character& actor);

        /// One issued inventory and its selected weapon.
        struct Equipment
        {
            /// @return Pointer-free quantities for this equipment's owner.
            protocol::Equipment Report() const noexcept;

            std::uint32_t Fitted = 0;                       ///< Suppressor state per weapon.
            Stock Items;                                    ///< Weapon instances and ammunition issued by the simulation.
            std::uint8_t Equipped = Inventory::WeaponCount; ///< Definition, or the catalogue limit for none.
        };

        /// @param issue Mission issue from BLACK's level start record.
        /// @param primary Primary definition after BLACK applies its reward selection.
        /// @param bonus The mission includes the bonus attachment.
        void MakeKit(const black::Loadout& issue, std::uint8_t primary, bool bonus) noexcept;

        const WeaponLibrary& library; ///< Immutable authored shot and reload actions.
        const RoomSettings& settings; ///< Server ammunition policy.

        /// Equipment belongs to the player's membership. Seats hold non-owning
        /// references while connected and never supply another player's loadout.
        struct InventoryRecord
        {
            std::uint32_t Owner = 0;                        ///< First admission for this record.
            Equipment Held;                                 ///< Exact live weapon and ammunition balances.
            std::optional<Equipment> Saved;                 ///< This player's own checkpoint.
            std::uint8_t LastUsed = Inventory::WeaponCount; ///< Weapon that started the current recovery, independent of selection.
            FireCadence Clock;                              ///< Firing delays survive link loss.
            Reload Loading;                                 ///< Pending magazine or shell insertion.
            bool Restored = false;                          ///< Apply the personal issue if the guest has to load the map again.
        };

        std::array<InventoryRecord, Member::Limit> inventory = {}; ///< Stable storage for a mission.
        std::array<InventoryRecord*, Capacity> active = {};        ///< Current routing to the backing records.
        std::uint64_t time = 0;                                    ///< Pauses with the simulation.
        bool running = false;                                      ///< Valid simulation clock and game state.
        std::optional<protocol::Equipment> restoring;              ///< Keep the server's checkpoint weapon selection through both native bonus branches.
        protocol::Equipment applied;                               ///< Last receipt applied to the local native inventory.
        std::uint8_t startLevel = 255;                             ///< Level that supplied the original mission kit.
        bool retry = false;                                        ///< BLACK is resuming a checkpoint.
        Equipment starting;                                        ///< Issued by the mission before anyone can collect supplies.
        std::uint32_t host = 0;                                    ///< Server incarnation.
        std::uint32_t spawn = 0;                                   ///< Advances at BLACK's respawn boundary, independent of streaming.
        std::uint32_t issued = 0;                                  ///< Last issue applied to these participants.
    };
}
