#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Events.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/Physics.hpp>

#include <bitset>
#include <deque>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace multiplayer::campaign
{
    /// Per-load journal of authoritative mission links and changes to placements.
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
        /// @param now Monotonic milliseconds, independent of display rate.
        void Update(const Player& local, black::World& world, std::uint64_t now);

        /// @param event Validated world record.
        /// @param world Loaded mission.
        /// @param now Current local monotonic time in milliseconds.
        void Receive(const Event& event, black::World& world, std::uint64_t now);

    private:
        /// A native damage transition or a dispatch to an authored script.
        struct Change
        {
            std::uint64_t ID;        ///< Persistent placement key.
            std::int16_t After;      ///< Resulting model state or -1.
            std::uint8_t Before;     ///< State that was broken, stable when the component table shrinks.
            std::uint8_t Part;       ///< Component hint or 255 for compact.
            std::uint8_t Unit;       ///< Resident file number.
            float Health = 0;        ///< Remaining durability when the model stays in the same state.
            std::uint16_t Index = 0; ///< Ordinal in a resident script list.
            std::uint8_t List = 255; ///< Authored script list, or 255 for a damage transition.
            bool Instigated = false; ///< The native call supplied an instigator.
            bool Transient = false;  ///< Skip short-lived cues during a baseline.
        };

        /// A resident unit being restored, followed by its live decisions.
        struct Deferred
        {
            std::size_t Index; ///< Entry in the mission history.
            bool Quiet;        ///< Suppress one-shot effects for the baseline.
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
        /// @param after Actual model state after the native call, or -1 for destruction.
        /// @param health Remaining durability if the state did not change.
        void Capture(const black::UnitProp& object, unsigned part, int before, int after, float health = 0);

        /// Physical state of a placement that BLACK can move without switching its model.
        struct Motion
        {
            black::Vector3 Position = {};    ///< Solver origin.
            black::Vector4 Orientation = {}; ///< Unit quaternion.
            black::Vector3 Linear = {};      ///< Linear velocity in metres per second.
            black::Vector3 Angular = {};     ///< Angular velocity in radians per second.

            /// @return Whether this sample is safe to apply to a live body.
            bool Valid() const noexcept;
            /// @param next Next validated authoritative frame.
            /// @param t Fraction of one network step.
            /// @return Intermediate translation, shortest-arc orientation and velocities.
            Motion Blend(const Motion& next, float t) const noexcept;
            /// Restore the solver's world-space frame before publishing its transform.
            /// @param body The resident fixture's current body.
            /// @param step Seconds per local solver step.
            void Apply(black::PhysicsBody& body, float step) const noexcept;
            /// @return Whether the integrator produced an identical pose and velocity.
            bool operator==(const Motion&) const noexcept = default;
        };

        /// No pointers to unloadable unit memory are retained.
        struct Placement
        {
            std::uint64_t ID;     ///< Instance identity.
            std::uint8_t Unit;    ///< Resident unit.
            std::uint8_t Fixture; ///< Rigid part in the assembly.
            bool Compound;        ///< Which unit pool owns the object.

            /// @return Stable key order across unit-buffer swaps.
            auto operator<=>(const Placement&) const noexcept = default;
        };

        /// Disposition of a physical registration in the authoritative solver.
        enum class Activity : std::uint8_t
        {
            Moving,  ///< Registered in the active list.
            Resting, ///< Asleep until the next impulse.
            Removed, ///< The contact pool has reclaimed this registration.
            Fixed    ///< Kinematic object, excluded from gravity and contact integration.
        };

        /// One coalesced sample rather than a history of every physics tick.
        struct Body
        {
            Motion Sample;                     ///< Most recent authoritative pose.
            Motion Previous;                   ///< Source pose during a guest blend.
            std::uint64_t Received = 0;        ///< Receipt time of the target pose.
            bool Blending = false;             ///< Interpolate a pair of consecutive live samples.
            int Hint = -1;                     ///< Last index, verified against the persistent key before use.
            std::uint64_t Next = 0;            ///< Earliest time to sample again.
            std::bitset<Capacity> Dirty = {};  ///< Peers which have not yet been sent this pose.
            bool Restore = false;              ///< Wait for the correct unit and collider.
            Activity State = Activity::Moving; ///< How the solver left this fixture.
            unsigned Attempts = 0;             ///< Retries when the registration table is full.
        };

        /// @param hooks Campaign lifetime order.
        /// @return Whether motion capture has its required title entries.
        bool InstallMotion(foundry::HookGroup& hooks);
        /// @param object Placement with a live solver registration.
        /// @param retiring Capture before BLACK releases the last contact.
        void Sample(const black::UnitProp& object, bool retiring);
        /// @param event Server-issued rigid body sample.
        /// @param now Local receipt time in milliseconds.
        void ReceiveMotion(const Event& event, std::uint64_t now);
        /// @param world Current simulation.
        /// @param now Monotonic milliseconds.
        void Simulate(black::World& world, std::uint64_t now);
        /// @param slot Destination with an up-to-date damage history.
        void SendMotion(std::uint8_t slot);

        /// @param hooks Campaign lifetime order.
        /// @return Whether the shared link dispatcher is available.
        bool InstallLinks(foundry::HookGroup& hooks);
        /// @param change Stable identity of the native target.
        /// @param slot Active unit containing the link.
        /// @param world Campaign whose local player can represent an instigator.
        /// @param quiet Restoring a baseline or a reloaded unit.
        /// @return True if the link was delivered or is intentionally local.
        bool Fire(const Change& change, const black::UnitSlot& slot, black::World& world, bool quiet);

        /// @param change Transition to remember for future joins and unit activations.
        /// @return Whether the history accepted this change.
        bool Remember(Change change);

        /// @param change Validated server decision.
        /// @param world Local mission.
        /// @param quiet Whether the decision predates this join.
        void ReceiveChange(const Change& change, black::World& world, bool quiet);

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
        std::map<Placement, Body> bodies;                                     ///< Latest physical state, retained across streaming.
        std::array<std::deque<Placement>, Capacity> motion;                   ///< One pending update per fixture and recipient.
        std::uint64_t nextSample = 0;                                         ///< Next host read of the active collision pool.
        std::deque<Deferred> deferred;                                        ///< Unit restoration and changes received during restoration.
        std::set<std::tuple<std::uint64_t, std::uint8_t, std::uint8_t>> seen; ///< Placement, unit and old model state.
        std::array<Cursor, Capacity> cursors = {};                            ///< Per-peer delivery progress.
        std::uint32_t owner = 0;                                              ///< Current host identity.
        std::uint8_t load = 0;                                                ///< Local mission generation.
        bool applying = false;                                                ///< Suppress reflected changes on guests.
    };
}
