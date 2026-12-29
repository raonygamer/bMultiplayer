#pragma once

#include <multiplayer/campaign/Rescue.hpp>

namespace multiplayer::campaign
{
    /// The server authorizes one recovery for each observed fall. Helpers progress independently.
    class MULTIPLAYER_API Recovery
    {
    public:
        /// @param network Active server session.
        /// @param local Server attempt, including the simulation-only route on a dedicated server.
        /// @param completed Number of objectives completed on the server.
        /// @param now Monotonic server time in milliseconds.
        void Update(API& network, const Player& local, unsigned completed, std::uint64_t now);

    private:
        /// State belongs to the server attempt and the admitted occupant, independent of guest load counters.
        struct Fall
        {
            std::array<Rescue, Capacity> Holds = {}; ///< Independent progress for each teammate.
            std::uint32_t Patient = 0;               ///< Assigned ID of the downed participant.
            unsigned Completed = 0;                  ///< Objective count when the fall began.
            std::uint8_t Unit = 0;                   ///< Streaming unit before the fall.
            std::uint32_t Helper = 0;                ///< Occupant used for the outstanding authorization.
            std::uint8_t Seat = Unassigned;          ///< Authorized helper's seat.
        };

        std::array<Fall, Capacity> falls = {}; ///< No state shared between casualties.
        std::uint32_t owner = 0;               ///< Current authority.
        std::uint8_t load = 0;                 ///< Attempt owned by the server.
    };
}
