#pragma once

#include <multiplayer/API.hpp>

#include <foundry/HookGroup.hpp>

namespace multiplayer::campaign
{
    /// Guests can open their own menus. Only the host can suspend the shared simulation.
    class Pause
    {
    public:
        /// @param hooks Lifetime of the campaign hooks.
        /// @return Whether this release exposes both native pause branches.
        bool Install(foundry::HookGroup& hooks);

        /// @param network Session after processing the incoming packets.
        /// @param local Mission and attempt being played.
        void Update(API& network, const Player& local);

        /// @return Whether the guest is waiting for the host to resume.
        bool IsLocked() const noexcept
        {
            return locked;
        }

        /// @return Whether the guest has a private menu over live gameplay.
        bool HasMenu() const noexcept
        {
            return menu;
        }

    private:
        bool guest = false;      ///< An admitted guest in a loaded mission.
        bool locked = false;     ///< Host pause for this attempt.
        bool owned = false;      ///< This guest entered a native pause on behalf of the host.
        bool menu = false;       ///< Local pause overlay, independent of the host's lock.
        std::uint32_t owner = 0; ///< Host whose pause state is current.
    };
}
