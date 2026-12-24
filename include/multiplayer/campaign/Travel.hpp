#pragma once

#include <multiplayer/API.hpp>
#include <multiplayer/campaign/AreaHistory.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/AreaTrigger.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/MissionObjects.hpp>

namespace multiplayer::campaign
{
    /// Shared script volumes and lifetime of BLACK's two resident unit buffers.
    class Travel
    {
    public:
        /// @param service Active co-op session.
        /// @param channel Ordered world actions for one-shot volumes.
        Travel(API& service, Events& channel);

        /// @param hooks Hooks installed for the mod's lifetime.
        /// @return Whether the title supplies all required area and streaming operations.
        bool Install(foundry::HookGroup& hooks);

        /// @param local Outgoing sample with the local boundary request.
        void Prepare(Player& local);
        /// @param local Most recent local sample.
        /// @param now Monotonic milliseconds.
        void Update(const Player& local, std::uint64_t now);
        /// @param world Ready mission where a regroup has just placed the player.
        /// @param helper Partner at the destination.
        void Placed(black::World& world, const Player& helper);

        /// Rechecks a guest's reported step against one resident area.
        /// @param event Validated record for both mission generations.
        /// @param world Ready host world.
        void Revisit(const Event& event, black::World& world);

    private:
        /// A boundary remains identifiable when a unit is deactivated or its memory reused.
        struct Crossing
        {
            std::uint64_t Key = 0; ///< Script identity of the doorway.
            int Target = 0;        ///< Requested next unit.
            int Direction = 0;     ///< Direction of the original crossing.
        };

        /// Progress through a single participant's movement history.
        struct Walker
        {
            std::uint32_t Participant = 0; ///< Occupant of the slot.
            std::uint8_t Load = 0;         ///< Remote mission generation.
            std::uint64_t Next = 0;        ///< First unread position.
            Crossing Reached;              ///< Most recent advance gate.
        };

        /// @param world Loaded world.
        /// @param unit Requested next buffer.
        /// @param caller Register containing the trigger at its advance call.
        /// @return Whether the original advance must wait for the squad.
        bool Hold(black::World& world, int unit, std::uint32_t caller);
        /// @param world Loaded world.
        /// @return True if a living participant still needs the current unit.
        bool Waiting(const black::World& world) const;
        /// @param objects Mission script table after the local player's tests.
        /// @param world Ready world.
        void Walk(black::MissionObjects& objects, black::World& world);
        /// @return Whether the aligned sweep argument is available.
        bool EnsurePoint();
        /// @param objects Live script table.
        /// @param world Loaded world.
        /// @param walker Partner traversing a segment.
        /// @param start Previous point or landing position.
        /// @param end Received feet.
        /// @param key A single reported script key, or zero to sweep the whole step.
        void Sweep(black::MissionObjects& objects, black::World& world, Walker& walker, const Vector& start, const Vector& end, std::uint64_t key = 0);
        /// @param world Loaded world to resume or null after a teardown.
        /// @param rearm Restore the one-shot trigger when the local player turns back.
        void Release(black::World* world, bool rearm);
        /// @param world World transitioning to its next unit.
        void Advance(black::World& world);

        AreaHistory history;                         ///< Shared one-shot scripts in both resident units.
        API& network;                                ///< Session and participant paths.
        std::array<Walker, Capacity> walkers = {};   ///< Per-slot movement cursors.
        black::GPointer<std::array<float, 4>> point; ///< Reused aligned title argument.
        Crossing pending;                            ///< Local deferred advance.
        std::uint32_t host = 0;                      ///< Current room identity.
        std::uint8_t load = 0;                       ///< Local mission generation.
        std::uint64_t missing = 0;                   ///< Start of a gap in teammate updates.
        bool stalled = false;                        ///< Only resume waits initiated here.
        bool advancing = false;                      ///< Reentering the title after the group has caught up.
    };
}
