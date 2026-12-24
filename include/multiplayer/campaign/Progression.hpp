#pragma once

#include <multiplayer/API.hpp>

#include <optional>

namespace multiplayer::campaign
{
    /// Drives an admitted guest through BLACK's own mission loader.
    class Progression
    {
    public:
        /// @param network Campaign service, after processing this frame's packets.
        /// @param local Current sample for the guest.
        /// @param now Monotonic time in milliseconds.
        void Update(API& network, const Player& local, std::uint64_t now);

    private:
        std::optional<std::uint8_t> followed; ///< Host load last joined, including a restart of the same mission.
        std::uint8_t generation = 0;          ///< Incarnation on this machine when joining the current host load.
        std::uint64_t nextLoad = 0;           ///< Earliest retry after a load request.
        bool playing = false;                 ///< Stops a manual quit from joining the same game immediately.
    };
}
