#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <foundry/HookGroup.hpp>

#include <optional>

namespace multiplayer::campaign
{
    /// Drives an admitted guest through BLACK's own mission loader.
    class MULTIPLAYER_API Progression
    {
    public:
        /// @param hooks Mod lifetime registrations.
        /// @param network Campaign service owned by the mod.
        /// @return Whether the native loadout selection is available.
        bool Install(foundry::HookGroup& hooks, API& network);

        /// @param network Current session.
        /// @param local Most recent local mission.
        /// @return Whether the guest can acknowledge this particular server load.
        bool Attached(const API& network, const Player& local) const noexcept;

        /// @param network Campaign service, after processing this frame's packets.
        /// @param local Current sample for the guest.
        /// @param now Monotonic time in milliseconds.
        void Update(API& network, const Player& local, std::uint64_t now);

    private:
        std::uint64_t deadline = 0;            ///< Latest time to wait for a mod's host settings.
        std::uint8_t preparing = 0;            ///< Host generation currently requested.
        std::uint8_t variant = 0;              ///< Host's retail weapon finish for this mission.
        std::uint8_t bonus = 0;                ///< Host's bonus M16A2 switch, including checkpoint retries.
        std::optional<std::uint8_t> followed;  ///< Host load last joined, including a restart of the same mission.
        std::optional<std::uint8_t> departing; ///< Do not acknowledge the mission being replaced.
        std::uint8_t generation = 0;           ///< Incarnation on this machine when joining the current host load.
        std::uint64_t nextLoad = 0;            ///< Earliest retry after a load request.
        bool interrupted = false;              ///< Lost sight of the host during an attached mission.
        std::uint32_t owner = 0;               ///< Host incarnation for the attached load.
    };
}
