#pragma once

#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Rescue.hpp>

namespace multiplayer::campaign
{
    /// The server authorizes one recovery for each observed fall. Helpers progress independently.
    class MULTIPLAYER_API Recovery
    {
    public:
        /// @param network Active server session.
        /// @param events Reliable recipient-addressed campaign events.
        /// @param local Server attempt, including the simulation-only route on a dedicated server.
        /// @param completed Number of objectives completed on the server.
        /// @param now Monotonic server time in milliseconds.
        void Update(API& network, Events& events, const Player& local, unsigned completed, std::uint64_t now);

        /// @param target Participant who fell.
        /// @param slot Seat providing the rescue.
        /// @param id Current occupant of that seat.
        /// @param checkpoint Whether the server observed a checkpoint.
        /// @return Decision before the world stream applies load and route stamps.
        static Event Grant(std::uint32_t target, std::uint8_t slot, std::uint32_t id, bool checkpoint) noexcept;
        /// @param event Received grant.
        /// @param target Current local participant.
        /// @param helper Expected helper identity.
        /// @return Whether this grant still refers to both original participants.
        static bool Matches(const Event& event, std::uint32_t target, std::uint32_t helper) noexcept;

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
