#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Events.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Game.hpp>

#include <bitset>
#include <set>
#include <tuple>
#include <vector>

namespace multiplayer::campaign
{
    /// Per-load journal of irreversible damage to mission placements.
    class MULTIPLAYER_API Scenery
    {
    public:
        /// @param service Current session.
        /// @param channel Reliable world traffic.
        Scenery(API& service, Events& channel);

        /// @param hooks Runtime lifetime group.
        /// @return Whether both native prop implementations are available.
        bool Install(foundry::HookGroup& hooks);

        /// @param local Active campaign load.
        void Prepare(const Player& local);

        /// @param local Active player.
        /// @param world Loaded mission.
        void Update(const Player& local, black::World& world);

        /// @param event Validated world record.
        /// @param world Loaded mission.
        void Receive(const Event& event, black::World& world);

    private:
        /// A single application of the model's damage chain.
        struct Change
        {
            std::uint64_t ID;    ///< Persistent placement key.
            std::int16_t After;  ///< Resulting model state or -1.
            std::uint8_t Before; ///< State that was broken, stable when the component table shrinks.
            std::uint8_t Part;   ///< Component hint or 255 for compact.
            std::uint8_t Unit;   ///< Resident file number.
        };

        /// Where one replica is in the reliable stream.
        struct Cursor
        {
            std::size_t Index = 0;         ///< Next change to enqueue.
            std::size_t Baseline = 0;      ///< Earlier changes predate this join.
            std::uint32_t Participant = 0; ///< Slot incarnation.
            std::uint8_t Load = 0;         ///< Recipient's load.
        };

        /// A compound break can also retire adjacent states without a Change call.
        struct Pending
        {
            std::uint64_t ID;             ///< Placement identity before the first change.
            std::uint8_t Unit;            ///< Resident unit, independent of the buffer index.
            std::uint8_t Age = 0;         ///< Subsequent title ticks observed.
            std::bitset<255> States = {}; ///< Original states, independent of the compacted indices.
        };

        /// @param prop Resident object before a native transition.
        /// @param unit Originating streaming unit.
        void Observe(const black::CompoundProp& prop, std::uint8_t unit);
        /// @param world Current authoritative simulation.
        void Reconcile(black::World& world);

        /// @param object Native prop being damaged.
        /// @param compact Select the simple or multipart resident pool.
        /// @return Whether local damage must await an authoritative transition.
        bool IsReplica(const black::UnitProp& object, bool compact) const noexcept;

        /// @param object Placement that is changing.
        /// @param part Component index or 255.
        /// @param before Old model state.
        /// @param destroy Native force-destruction flag.
        void Capture(const black::UnitProp& object, unsigned part, int before, bool destroy);

        /// @param change Transition to remember for future joins and unit activations.
        void Remember(Change change);

        /// @param change Transition to validate against a loaded model.
        /// @param world Loaded mission.
        /// @param quiet Skip live damage when restoring history.
        /// @return True when the transition changed a live object.
        bool Apply(const Change& change, black::World& world, bool quiet);

        /// @param slot Destination player.
        /// @param local Current sample.
        void Flush(std::uint8_t slot, const Player& local);

        API& network;                                                         ///< Active room.
        Events& events;                                                       ///< Reliable world delivery.
        std::vector<Pending> pending;                                         ///< Only recently changed multipart placements.
        std::vector<Change> history;                                          ///< Native changes in causal order.
        std::set<std::tuple<std::uint64_t, std::uint8_t, std::uint8_t>> seen; ///< Placement, unit and old model state.
        std::array<Cursor, Capacity> cursors = {};                            ///< Per-peer delivery progress.
        std::size_t replay = 0;                                               ///< Next entry to restore after a unit reset.
        std::uint32_t owner = 0;                                              ///< Current host identity.
        std::uint8_t load = 0;                                                ///< Local mission generation.
        bool applying = false;                                                ///< Suppress reflected changes on guests.
    };
}
