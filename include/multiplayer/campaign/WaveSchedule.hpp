#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/SpawnRate.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <span>

namespace multiplayer::campaign
{
    /// Hosts group the points activated by one simulation tick, including
    /// later arrivals whose individual script delays have not elapsed.
    class MULTIPLAYER_API WaveSchedule
    {
    public:
        /// One mission-owned spawn. Keep no title pointers across streaming.
        struct Entry
        {
            Identity Source;   ///< Mission key of the spawn.
            Identity Soldier;  ///< Current independent occupant, if deployed.
            float Delay;       ///< Original offset from this wave's activation.
            std::size_t Batch; ///< Wave shared by these points.
            bool Cleared;      ///< The prelude soldier died or relinquished its slot.
        };

        /// @param source Spawn identity.
        /// @return Its existing reservation or null.
        Entry* Find(Identity source) noexcept;

        /// @param soldier Identity of a deployed reinforcement.
        /// @return Whether it belongs to a scripted attack rather than a patrol.
        bool Required(Identity soldier) const noexcept;

        /// Discard the previous mission's reservations and fractional credit.
        void Reset() noexcept;

        /// @param source Newly armed spawn.
        /// @param unit Native owning unit, including the adjoining resident unit.
        /// @param now Simulation time of this update.
        /// @param delay Initial stagger within the wave.
        /// @param scale Host's multiplier in quarters.
        /// @param required Whether deaths or triggers are needed by a mission script.
        /// @return The reservation, or null to let BLACK handle an overflow.
        Entry* Begin(Identity source, std::uint32_t unit, float now, float delay, std::uint8_t scale, bool required) noexcept;

        /// @param entry Active reservation.
        /// @param now Simulation time.
        /// @return Whether the original script should be left untouched this tick.
        bool Hold(const Entry& entry, float now) const noexcept;

        /// @param entry Active reservation.
        /// @return Whether the script should consume an optional wave without making soldiers.
        bool Skip(const Entry& entry) const noexcept;

        /// @param entry Active reservation.
        /// @param now Simulation time.
        /// @return Whether an unlinked soldier is due.
        bool Due(const Entry& entry, float now) const noexcept;

        /// Check whether another entrance belongs to this pass and has already served its soldier.
        /// @param waiting Blocked extra that has reached its scheduled time.
        /// @param other Candidate reservation from this schedule.
        /// @param now Simulation time.
        /// @return Whether the host may check this entrance for proximity and clearance.
        bool CanReuse(const Entry& waiting, const Entry& other, float now) const noexcept;

        /// @param entry An extra soldier denied space by the level, pool or players.
        /// @param now Simulation time. Never hold up mission logic indefinitely.
        void Retry(Entry& entry, float now) const noexcept;

        /// @param entry Finished, disarmed or unloaded spawn.
        void Release(Entry& entry) noexcept;

        /// @param now Simulation time. Start the next pass only after the entire last pass fell.
        void Advance(float now) noexcept;

        /// @return Active reservations and empty slots, identified by zero source keys.
        std::span<Entry> Entries() noexcept
        {
            return entries;
        }

        /// @return Whether no point has a pending wave or final pass.
        bool Empty() const noexcept
        {
            return count == 0;
        }

    private:
        /// Points with script links advance their own counters, independently of ambient guards.
        struct Wave
        {
            std::uint32_t Unit;      ///< Mission group, independent of the host's current unit.
            float Activation = -1.f; ///< First tick at which these points were eligible.
            float Start;             ///< Launch time for the next pass.
            unsigned Passes;         ///< Remaining passes including the original.
            unsigned Members;        ///< Number of reserved spawns.
            bool Required;           ///< Do not skip script-linked cohorts.
            float LastActive = -1.f; ///< Last tick with a deployed member of this pass.
        };

        static constexpr float Intermission = 2.5f;           ///< Pause between attacks and grace period to clear an entrance.
        static constexpr auto Limit = 4 * protocol::NPCCount; ///< Room for delayed spawns and both resident units.
        std::array<Entry, Limit> entries{};                   ///< One per armed point, independent of actor slot recycling.
        std::array<Wave, Limit> waves{};                      ///< Index shared across the point's successive passes.
        std::size_t count = 0;                                ///< Fast path when no wave is waiting.
        SpawnRate rate;                                       ///< Fractional credit across entire waves.
    };
}
