#pragma once

#include <multiplayer/protocol/Mission.hpp>

namespace multiplayer::campaign
{
    /// Personal counters belong to a room member, even if their connection or seat changes.
    struct Score
    {
        std::uint32_t Owner = 0;  ///< Admission record, distinct from the current route.
        std::uint16_t Kills = 0;  ///< Enemy deaths confirmed by the server.
        std::uint16_t Deaths = 0; ///< Distinct falls, including those followed by a revive.
        bool Down = false;        ///< Last authoritative life state.

        /// @param owner Current occupant of the persistent record.
        /// @return This record, cleared if it was reassigned.
        Score& Bind(std::uint32_t owner) noexcept
        {
            if (Owner != owner)
                *this = { owner };
            return *this;
        }

        /// @param down Whether the server has put the player in spectator mode.
        void Observe(bool down) noexcept
        {
            if (down && !Down && Deaths != UINT16_MAX)
                ++Deaths;
            Down = down;
        }

        /// Credit one enemy, saturating rather than rolling over during a long encounter.
        void Kill() noexcept
        {
            if (Kills != UINT16_MAX)
                ++Kills;
        }
    };

    /// Server ledger and the immutable result that survives the transition to BLACK's results page.
    class MULTIPLAYER_API Scorecard
    {
    public:
        /// @param service Current membership and authoritative player samples.
        explicit Scorecard(API& service) noexcept;

        /// @param local Current mission and load generation.
        void Update(const Player& local) noexcept;
        /// @param slot Server-resolved owner of an enemy kill.
        void Kill(std::uint8_t slot) noexcept;
        /// Carry this mission's scores across a checkpoint retry.
        void Continue() noexcept;
        /// @param result Ordered report to populate on the host.
        void Capture(protocol::MissionResult& result) noexcept;
        /// @param result Server's last report for this load.
        void Finish(const protocol::MissionResult& result) noexcept;

        /// @return Results for this room only, or null outside a completed co-op mission.
        const protocol::MissionResult* GetResult() const noexcept;
        /// @param slot Participant route at completion.
        /// @return Callsign at completion, before a new player can take the seat.
        std::string_view GetName(std::uint8_t slot) const noexcept;

    private:
        /// @param slot Currently connected human.
        /// @return A record bound to its persistent owner or null during admission.
        Score* Find(std::uint8_t slot) noexcept;

        API& network;                                            ///< Room source.
        std::array<Score, Member::Limit + 1> players = {};       ///< The host has a separate record at the end.
        protocol::MissionResult final = {};                      ///< Frozen counts during the results movie.
        std::array<decltype(Player::Name), Capacity> names = {}; ///< Frozen names matched by participant ID.
        std::uint32_t server = 0;                                ///< Scope for admission records.
        std::uint8_t level = 0;                                  ///< Mission resource.
        std::uint8_t load = 0;                                   ///< Generation on this machine.
        bool retry = false;                                      ///< Next load is a checkpoint continuation.
        bool finished = false;                                   ///< Sealed once before the fade.
    };
}
