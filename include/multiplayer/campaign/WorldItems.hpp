#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/PickupShare.hpp>
#include <multiplayer/campaign/Supplies.hpp>

#include <foundry/HookGroup.hpp>

#include <array>
#include <deque>
#include <unordered_map>
#include <vector>

namespace multiplayer::campaign
{
    class Injuries;
    class Actors;
    class Sightline;

    /// Arbitrates mission pickups and player transfers on the title thread.
    class MULTIPLAYER_API WorldItems
    {
    public:
        /// @param service Active party.
        /// @param channel Ordered campaign messages.
        /// @param options Effective room rules.
        /// @param supplies Authoritative equipment balances.
        /// @param health Authoritative immediate-use kit effects.
        /// @param actors Native partner bodies on this server.
        /// @param sight Reusable world obstruction query.
        WorldItems(API& service, Events& channel, const RoomSettings& options, Armory& supplies, Injuries& health, Actors& actors, Sightline& sight) noexcept;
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

        /// @return Whether a predicted inventory change has yet to settle.
        bool Transferring() const noexcept
        {
            return request.has_value() || selection.has_value() || exchanging;
        }

    private:
        /// One ground object bound to a slot in the title's paged pool.
        struct Placed
        {
            Parcel Item;                                 ///< Transferable contents.
            std::uint32_t SpawnFrame;                    ///< Native allocation in this slot, local to this process.
            std::uint64_t Locked = 0;                    ///< Owner grace period, in milliseconds.
            bool Reserved = false;                       ///< Awaiting debit by the original holder.
            std::uint64_t Supported = 0;                 ///< Milliseconds of continuous low vertical motion on the host.
            std::uint64_t Sample = 0;                    ///< Last server observation or start of the guest blend, in milliseconds.
            Joint From{};                                ///< Displayed transform when a new sample arrived.
            bool Moving = false;                         ///< Interpolate this guest pickup until its next target is reached.
            std::optional<std::array<float, 2>> Donor{}; ///< Automatic pickup waits for the donor to step away from the release point.

            std::uint32_t Secondary = 0;  ///< Server-only under-barrel stock.
            std::uint32_t ReleasedBy = 0; ///< Original connection, invalid after seat reuse.

            /// @param pickup Current contents of the same pool slot.
            /// @return Whether the original object still occupies this slot.
            bool Matches(const black::Pickup& pickup) const noexcept;
        };

        /// Recent host samples compensate for transport time without granting extra reach.
        struct ReachSample
        {
            Vector Feet = {};     ///< Server feet.
            float Height = 0;     ///< Stance at this sample.
            std::uint64_t At = 0; ///< Server time.
        };

        /// At most one in-flight transaction per connection.
        struct Peer
        {
            std::uint32_t Identity = 0;                 ///< Session incarnation, never a nickname.
            std::uint8_t Load = 0;                      ///< Remote mission attempt.
            bool Ready = false;                         ///< Initial world items sent for this placement.
            std::uint32_t Last = 0;                     ///< Last processed request.
            std::optional<protocol::ItemInput> Pending; ///< Valid ticket waiting on a draw or a native removal.
            std::uint64_t WaitUntil = 0;                ///< Bounded wait, never extended by a retry.
            std::optional<Transfer> Held;               ///< Host reservation for this peer.
            std::uint64_t Expires = 0;                  ///< Host deadline for an unconfirmed grant.
            std::uint32_t Body = 0;                     ///< Last observed placement.
            std::uint8_t Unit = 0;                      ///< Contact history never crosses unit boundaries.
            std::array<ReachSample, 8> History = {};    ///< At most 150 ms of server reach.
            std::size_t Cursor = 0;                     ///< Next sample slot.
            std::optional<Collection> Plan;             ///< Actual inventory change reserved on the server.
            std::optional<Parcel> Replacement;          ///< Additional world slot held for a weapon swap.
            std::deque<Transfer> Outbox;                ///< Backpressure while draining a late-join baseline.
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
        /// @param index Native slot from the local manager.
        /// @param placed Server-issued identity and the local object lifetime.
        void Bind(std::size_t index, const Placed& placed);
        /// @param index Slot whose association has retired. Does not remove a native object.
        void Unbind(std::size_t index);
        /// @param key Host-issued identifier.
        /// @return Index of the matching local object while still present.
        std::optional<std::size_t> Locate(const Parcel& key) const;
        /// @param item Newly placed or held object.
        /// @param reserved Keep the object out of collision until the owner commits.
        /// @param owner Authoritative release pose, null for a replica.
        /// @return Whether the native pool accepted this drop.
        bool Place(Parcel& item, bool reserved, const Player* owner = nullptr);
        /// @param placed Live ground entry.
        /// @param pickup Matching native object on the host.
        void Observe(Placed& placed, black::Pickup& pickup);
        /// @param update Validated host sample for an already placed drop.
        void Move(const Parcel& update);
        /// @param placed Guest interpolation state.
        /// @param pickup Matching native replica.
        void Follow(Placed& placed, black::Pickup& pickup);
        /// @param item Used or cancelled item.
        void Remove(const Parcel& item);
        /// @param index Native slot to retire without triggering a local collection.
        void Erase(std::size_t index);
        /// @param item Pickup which must stay gone on reload of its unit.
        void Remember(const Parcel& item);
        /// @param item Script pickup or server-created loose item.
        /// @return Existing personal balances, including after native removal by the host.
        PickupShare* Shares(const Parcel& item) noexcept;
        /// @param item Real pickup identified by the server.
        /// @param player Persistent guest identity or the host record.
        /// @return Remaining material for this player under the applicable distribution rule.
        std::optional<Parcel> Portion(const Parcel& item, Member player);
        /// @param item Shared pickup the host just finished collecting.
        void Retain(const Parcel& item);
        /// @param slot Guest entering this attempt.
        void Baseline(std::uint8_t slot);
        /// @param action Committed placement or collection.
        /// @param item Affected world object.
        void Publish(Exchange action, const Parcel& item);
        /// @param slot Recipient.
        /// @param message Ordered action, retained over transport backpressure.
        void Send(std::uint8_t slot, const Transfer& message);
        /// @param slot Peer whose pending choice must be released.
        void Cancel(std::uint8_t slot);
        /// @param slot Guest with a deployed character.
        /// @param player Authoritative pose.
        void Service(std::uint8_t slot, const Player& player);
        /// @param slot Guest holding an interaction ticket.
        /// @param input Command for this body and unit.
        void Request(std::uint8_t slot, const protocol::ItemInput& input);
        /// @param slot Guest holding the original ticket.
        /// @return Whether the full inventory and world change succeeded.
        bool Commit(std::uint8_t slot);
        /// @param slot Character tested for contact.
        /// @param item Server pickup and its original contact point.
        /// @return Whether the guest could reach the item without passing through cover.
        bool Reachable(std::uint8_t slot, const Parcel& item);
        /// @param parcel Reserved voluntary drop or removed weapon.
        /// @param secondary Secondary rounds travelling with the weapon.
        void Release(const Parcel& parcel, std::uint32_t secondary);
        /// @param action Claim or voluntary drop.
        /// @param item Expected pickup or desired stack.
        void Begin(Exchange action, const Parcel& item);
        /// @param message Host's reply to our pending request.
        void Reply(const Transfer& message);
        /// @param committed True if the native transfer succeeded.
        void Finish(bool committed);
        /// @param index Pickup pool slot.
        /// @param owner Slot of the player who relinquished this weapon or Unassigned for native loot.
        void Track(std::size_t index, std::uint8_t owner);
        /// @param index Slot BLACK has freed or recycled independently of an exchange.
        void Displace(std::size_t index);
        /// @param item Validated outgoing inventory stack.
        /// @return Whether to try again on the next title tick before debiting the holder.
        bool WaitForSlot(const Parcel& item);
        /// @return Whether a stale script pickup or distant loose drop is yielding a slot.
        bool Park();
        /// @param item Candidate for local eviction.
        /// @return Whether a local or server-side transaction still needs the binding.
        bool InUse(const Parcel& item) const noexcept;
        /// @param placed A live pickup that has lost its physical slot.
        /// @return Whether it can be restored from its logical contents.
        bool Defer(const Placed& placed);
        /// Return loose loot to the nearest available native slots.
        void Restock();
        /// @param text Message to display for the next few seconds.
        void Report(std::string_view text) noexcept;
        /// Starts the drop once the held weapon has been safely put away.
        void Deposit();

        API& network;                                           ///< Session lifetime exceeds this object.
        Events& events;                                         ///< World stream addressed to the target mission load.
        const RoomSettings& settings;                           ///< Established host preferences.
        Injuries& injuries;                                     ///< Committed first aid.
        Armory& armory;                                         ///< Per-participant supplies.
        Actors& actors;                                         ///< Host character dimensions.
        Sightline& sight;                                       ///< Shared cover checks on the simulation thread.
        std::array<Peer, Capacity> peers;                       ///< Per-connection state.
        std::deque<std::optional<Placed>> ground;               ///< Bindings indexed by local slot. References survive page growth.
        std::unordered_map<std::uint64_t, std::size_t> drops;   ///< Server key to active loose slot, including reserved transfers.
        std::unordered_map<std::uint64_t, PickupShare> mission; ///< Personal mission pickups, indexed by the title's object keys.
        std::unordered_map<std::uint64_t, PickupShare> loose;   ///< AI drops, including resting items already taken by the host.
        std::deque<std::uint64_t> retained;                     ///< At most one extra native pool of host-consumed loose supplies.
        std::vector<Parcel> taken;                              ///< Consumed script keys retained through unit changes.
        std::vector<Placed> waiting;                            ///< Unbound drops, including the owner's magazine and secondary reserve.
        std::optional<Transfer> request;                        ///< Outstanding local request.
        std::optional<Item> selection;                          ///< Carried stack to remove only after successful placement.
        std::uint32_t host = 0;                                 ///< Current session identity.
        std::uint32_t sequence = 0;                             ///< Request sequence.
        std::uint64_t serial = 0;                               ///< Unique drop number within this host mission.
        std::uint64_t clock = 0;                                ///< Current tick.
        std::uint64_t until = 0;                                ///< Deadline for local draw or collision.
        std::uint64_t clear = 0;                                ///< End of status message.
        std::uint64_t nextPlacement = 0;                        ///< Bounded retry for native slots freed outside the transfer hooks.
        std::string_view status;                                ///< Static text only.
        std::uint8_t load = 0;                                  ///< Local mission number.
        std::uint8_t unit = 0;                                  ///< Last observed unit.
        std::uint8_t level = 0;                                 ///< Current disc level.
        std::uint16_t remainder = 0;                            ///< Rounds which would not fit in the recipient's reserve.
        std::uint16_t rounds = 0;                               ///< Quantity for the current ammo contact only.
        bool ready = false;                                     ///< Attached to this load.
        bool synced = false;                                    ///< Initial state received.
        bool granting = false;                                  ///< Re-entering the native weapon decision on the guest.
        bool removing = false;                                  ///< Applying a remote removal without triggering a second collection.
        bool exchanging = false;                                ///< Native full-slot weapon replacement.
    };
}
