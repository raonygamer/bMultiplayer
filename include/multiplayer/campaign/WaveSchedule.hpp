#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/SpawnRate.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <span>

namespace multiplayer::campaign
{
    /// One host reservation per authored attack, including delayed arrivals.
    class MULTIPLAYER_API WaveSchedule
    {
    public:
        static constexpr auto Limit = 4 * protocol::NPCCount; ///< Delayed arrivals in both resident units.

        /// One distinct entrance armed by the same mission event.
        struct Arrival
        {
            Identity Source; ///< Stable key, independent of pool and unit slot reuse.
            float Delay;     ///< Authored arrival time relative to this activation.
            bool Required;   ///< This character carries a gate or death route.
        };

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

        /// Reserve one attack as a unit. Isolated guards, partial or repeated reservations
        /// and overflow leave the native script alone without spending fractional credit.
        /// @param attack Distinct newly armed entrances of one trigger or opening formation.
        /// @param now Simulation time when the event fired.
        /// @param scale Host's wave multiplier in quarters.
        /// @return Whether this complete attack has a reservation.
        bool Begin(std::span<const Arrival> attack, float now, std::uint8_t scale) noexcept;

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
        /// All entrances in one attack share a single completion barrier.
        struct Wave
        {
            float Start;             ///< Launch time for the next pass.
            unsigned Passes;         ///< Remaining passes including the original.
            unsigned Members;        ///< Number of reserved spawns.
            bool Required;           ///< Do not skip script-linked cohorts.
            float LastActive = -1.f; ///< Last tick with a deployed member of this pass.
        };

        static constexpr float Intermission = 2.5f; ///< Pause between attacks and grace period to clear an entrance.
        std::array<Entry, Limit> entries{};         ///< One per armed point, independent of actor slot recycling.
        std::array<Wave, Limit> waves{};            ///< Index shared across the point's successive passes.
        std::size_t count = 0;                      ///< Fast path when no wave is waiting.
        SpawnRate rate;                             ///< Fractional credit across entire waves.
    };
}
