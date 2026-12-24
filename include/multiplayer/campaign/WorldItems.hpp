#pragma once

#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/campaign/Supplies.hpp>

#include <foundry/HookGroup.hpp>

#include <array>
#include <deque>
#include <vector>

namespace multiplayer::campaign
{
    /// Arbitrates mission pickups and player transfers on the title thread.
    class WorldItems
    {
    public:
        /// @param service Active party.
        /// @param channel Ordered campaign messages.
        /// @param options Effective room rules.
        WorldItems(API& service, Events& channel, const RoomSettings& options) noexcept;
        /// @param hooks Registrations owned until mod shutdown.
        /// @return Whether the collection and swap routines matched this title.
        bool Install(foundry::HookGroup& hooks);
        /// @param player Sample for this attempt, including loading frames.
        void Prepare(const Player& player);
        /// @param player Current local player.
        /// @param now Monotonic time in milliseconds.
        void Update(const Player& player, std::uint64_t now);
        /// @param source Authenticated slot in the session.
        /// @param message World event for this mission generation.
        void Receive(std::uint8_t source, const Event& message);
        /// @param item Player selection to drop, using its current magazine or a single supply stack.
        void Drop(Item item);
        /// @return Brief in-inventory response to the most recent request.
        std::string_view Status() const noexcept;

    private:
        /// One ground object bound to a slot in the title's 64-element pool.
        struct Placed
        {
            Parcel Item;              ///< Transferable contents.
            std::uint64_t Locked = 0; ///< Owner grace period, in milliseconds.
            bool Reserved = false;    ///< Awaiting debit by the original holder.
        };

        /// At most one in-flight transaction per connection.
        struct Peer
        {
            std::uint32_t Identity = 0;           ///< Session incarnation, never a nickname.
            std::uint8_t Load = 0;                ///< Remote mission attempt.
            bool Ready = false;                   ///< Peer explicitly supports item events.
            std::uint32_t Last = 0;               ///< Last processed request.
            std::optional<Transfer> Held;         ///< Host reservation for this peer.
            std::optional<std::uint8_t> Replaced; ///< Weapon allowed to emerge from a native swap.
            std::deque<Transfer> Outbox;          ///< Backpressure while draining a late-join baseline.
        };

        /// @return Whether the player is in a synchronized mission with native pickups.
        bool Enabled() const noexcept;
        /// @param pickup Touched item in title memory.
        /// @param weapon Whether the player pressed Interact to pick up a weapon.
        /// @return True to run the title's own collection routine.
        bool Touch(black::Pickup& pickup, bool weapon);
        /// @param pickup Item collected by the title.
        /// @return Whether the entire object was collected and can be removed.
        bool Collected(black::Pickup& pickup);
        /// @param pickup Native pickup.
        /// @return Stable script or synchronized drop identity, if this item participates.
        std::optional<Parcel> Identify(const black::Pickup& pickup) const;
        /// @param key Host-issued identifier.
        /// @return Index of the matching local object while still present.
        std::optional<std::size_t> Locate(const Parcel& key) const;
        /// @param item Newly placed or held object.
        /// @param reserved Keep the object out of collision until the owner commits.
        /// @return Whether the native pool accepted this drop.
        bool Place(const Parcel& item, bool reserved);
        /// @param item Used or cancelled item.
        void Remove(const Parcel& item);
        /// @param item Pickup which must stay gone on reload of its unit.
        void Remember(const Parcel& item);
        /// @param action Committed placement or collection.
        /// @param item Affected world object.
        void Publish(Exchange action, const Parcel& item);
        /// @param slot Recipient.
        /// @param message Ordered action, retained over transport backpressure.
        void Send(std::uint8_t slot, const Transfer& message);
        /// @param slot Peer whose pending choice must be released.
        void Cancel(std::uint8_t slot);
        /// @param source Guest asking to take or place an item.
        /// @param request Validated item request.
        void Request(std::uint8_t source, Transfer request);
        /// @param message Host's reply to our pending request.
        void Reply(const Transfer& message);
        /// @param committed True if the native transfer succeeded.
        void Finish(bool committed);
        /// @param index Pickup pool slot.
        /// @param owner Slot of the player who relinquished this weapon.
        void Track(std::size_t index, std::uint8_t owner);
        /// @param text Message to display for the next few seconds.
        void Report(std::string_view text) noexcept;
        /// Starts the drop once the held weapon has been safely put away.
        void Deposit();

        API& network;                                 ///< Session lifetime exceeds this object.
        Events& events;                               ///< World stream addressed to the target mission load.
        const RoomSettings& settings;                 ///< Established host preferences.
        std::array<Peer, Capacity> peers;             ///< Per-connection state.
        std::array<std::optional<Placed>, 64> ground; ///< Native pickup pool bindings.
        std::vector<Parcel> taken;                    ///< Consumed script keys retained through unit changes.
        std::vector<Parcel> waiting;                  ///< Remote drops pending free world slots.
        std::optional<Transfer> request;              ///< Outstanding local request.
        std::optional<Item> selection;                ///< Carried stack to remove only after successful placement.
        std::uint32_t host = 0;                       ///< Current session identity.
        std::uint32_t sequence = 0;                   ///< Request sequence.
        std::uint64_t serial = 0;                     ///< Unique drop number within this host mission.
        std::uint64_t clock = 0;                      ///< Current tick.
        std::uint64_t until = 0;                      ///< Deadline for local draw or collision.
        std::uint64_t clear = 0;                      ///< End of status message.
        std::string_view status;                      ///< Static text only.
        std::uint8_t load = 0;                        ///< Local mission number.
        std::uint8_t unit = 0;                        ///< Last observed unit.
        std::uint8_t level = 0;                       ///< Current disc level.
        std::uint16_t remainder = 0;                  ///< Rounds which would not fit in the recipient's reserve.
        std::uint16_t rounds = 0;                     ///< Quantity for the current ammo contact only.
        bool ready = false;                           ///< Attached to this load.
        bool synced = false;                          ///< Initial state received.
        bool granting = false;                        ///< Re-entering the native weapon decision on the guest.
        bool removing = false;                        ///< Applying a remote removal without triggering a second collection.
        bool exchanging = false;                      ///< Native full-slot weapon replacement.
        bool retry = false;                           ///< Some remote objects need a free slot.
    };
}
