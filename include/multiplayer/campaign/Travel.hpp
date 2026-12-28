#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>
#include <multiplayer/campaign/AreaHistory.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/AreaTrigger.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/MissionObjects.hpp>

namespace multiplayer::campaign
{
    class Actors;

    /// Shared script volumes and lifetime of BLACK's two resident unit buffers.
    class MULTIPLAYER_API Travel
    {
    public:
        /// @param service Active co-op session.
        /// @param players Bodies belonging to the server's players.
        Travel(API& service, const Actors& players);

        /// @param hooks Hooks installed for the mod's lifetime.
        /// @return Whether the title supplies all required area and streaming operations.
        bool Install(foundry::HookGroup& hooks);

        /// @param local Outgoing sample with the local boundary request.
        void Prepare(Player& local);
        /// @param local Most recent local sample.
        void Update(const Player& local);
        /// @param world Ready mission where a regroup has just placed the player.
        /// @param helper Partner at the destination, if the host is following a known crossing.
        void Placed(black::World& world, const Player* helper = nullptr);

        /// @param slot Partner the simulation just placed.
        /// @param leader Living teammate at the destination.
        void Arrived(std::uint8_t slot, std::uint8_t leader) noexcept;
        /// @param slot Guest route on the server.
        /// @param peer Character in the current unit.
        /// @return Whether the server has observed this character at the streaming gate.
        bool AtGate(std::uint8_t slot, const Player& peer) const noexcept;
        /// @param slot Player the solver wants to move away from an overlapping landing.
        /// @param peer Current server pose for that player.
        /// @param other Earlier occupant who would anchor the new landing.
        /// @return Whether separating the two can preserve a confirmed arrival.
        bool CanSeparate(std::uint8_t slot, const Player& peer, std::uint8_t other) const noexcept;
        /// @param unit Gate the server acknowledged for this guest, or zero after leaving it.
        void Confirm(std::uint8_t unit) noexcept;

    private:
        /// A boundary remains identifiable when a unit is deactivated or its memory reused.
        struct Crossing
        {
            std::uint64_t Key = 0; ///< Script identity of the doorway.
            int Target = 0;        ///< Requested next unit.
            int Direction = 0;     ///< Direction of the original crossing.
        };

        /// Proof that the server itself landed a player alongside a specific active crossing.
        struct Arrival
        {
            std::uint32_t Member = 0;          ///< Human admitted to the placed seat.
            std::uint32_t Placement = 0;       ///< Exact discontinuity, invalidated on another landing.
            std::uint32_t Leader = 0;          ///< Human already at the door.
            std::uint32_t LeaderPlacement = 0; ///< Landing that reached the door.
            std::uint8_t Seat = Unassigned;    ///< Route of that human.
            Crossing Gate;                     ///< Original approach to this door.
        };

        /// Progress through a single participant's movement history.
        struct Walker
        {
            std::uint32_t Participant = 0; ///< Occupant of the slot.
            std::uint8_t Load = 0;         ///< Remote mission generation.
            std::uint64_t Next = 0;        ///< First unread position.
            Crossing Reached;              ///< Most recent advance gate.
            int Activate = 0;              ///< Unit whose activation volume this body touched.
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
        /// @param objects Live script table.
        /// @param world Loaded world.
        /// @param slot Server route of the moving partner.
        /// @param walker Partner traversing a segment.
        /// @param start Previous point or landing position.
        /// @param end Received feet.
        /// @param actor Current player body on the server.
        void Sweep(black::MissionObjects& objects, black::World& world, std::uint8_t slot, Walker& walker, const Vector& start, const Vector& end, black::Character& actor);
        /// @param slot Route of the player to check.
        /// @return Current server-observed gate or an empty crossing.
        Crossing Reached(std::uint8_t slot) const noexcept;
        /// @param slot Player physically touching the door.
        /// @param gate Crossing measured on the player's own path.
        /// @return Direct crossing with the original approach when placed in the trigger.
        Crossing Enter(std::uint8_t slot, Crossing gate) noexcept;
        /// @param slot Admitted human at the gate.
        /// @param peer Latest server pose for that human.
        /// @return Whether this landing still belongs to a nearby teammate's pending crossing.
        bool Accompanied(std::uint8_t slot, const Player& peer) const noexcept;

        /// @param world Loaded world to resume or null after a teardown.
        /// @param rearm Restore the one-shot trigger when the local player turns back.
        void Release(black::World* world, bool rearm);
        /// @param world World transitioning to its next unit.
        void Advance(black::World& world);

        AreaHistory history;                         ///< Shared one-shot scripts in both resident units.
        API& network;                                ///< Session and participant paths.
        std::array<Arrival, Capacity> arrivals = {}; ///< Late joins and regroups that bypassed the thin trigger.
        std::array<Walker, Capacity> walkers = {};   ///< Per-slot movement cursors.
        const Actors& actors;                        ///< Server characters with individual colliders.
        Crossing pending;                            ///< Local deferred advance.
        std::uint32_t host = 0;                      ///< Current room identity.
        std::uint8_t load = 0;                       ///< Local mission generation.
        std::uint8_t confirmed = 0;                  ///< Server decision for the local guest, independent of native trigger prediction.
        bool stalled = false;                        ///< Only resume waits initiated here.
        bool advancing = false;                      ///< Reentering the title after the group has caught up.
    };
}
