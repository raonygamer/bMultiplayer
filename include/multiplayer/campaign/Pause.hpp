#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <foundry/HookGroup.hpp>

#include <optional>

namespace multiplayer::campaign
{
    /// Guests can open their own menus. Only the host can suspend the shared simulation.
    class MULTIPLAYER_API Pause
    {
    public:
        /// @param hooks Lifetime of the campaign hooks.
        /// @return Whether this release exposes both native pause branches.
        bool Install(foundry::HookGroup& hooks);

        /// @param network Session after processing the incoming packets.
        /// @param local Mission and attempt being played.
        void Update(API& network, const Player& local);

        /// @param network Session holding the most recent PAUS sample.
        /// @param host Current host sample, including the mission and load number.
        /// @return Whether the host suspended this attempt, or no value until both samples agree.
        static std::optional<bool> HostLock(const API& network, const Player& host) noexcept;

        /// @return Whether the guest is waiting for the host to resume.
        bool IsLocked() const noexcept
        {
            return locked;
        }

        /// @return Whether the guest has a private menu over a live or suspended mission.
        bool HasMenu() const noexcept
        {
            return menu;
        }

    private:
        bool dedicated = false;  ///< Ignore local input on the server's streaming anchor.
        bool guest = false;      ///< An admitted guest in a loaded mission.
        bool locked = false;     ///< Host pause for this attempt.
        bool owned = false;      ///< This guest entered a native pause on behalf of the host.
        bool menu = false;       ///< Local pause overlay, independent of the host's lock.
        std::uint32_t owner = 0; ///< Host whose pause state is current.
    };
}
