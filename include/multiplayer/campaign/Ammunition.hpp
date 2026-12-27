#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/Reserves.hpp>

#include <foundry/HookGroup.hpp>

#include <atomic>

namespace multiplayer::campaign
{
    /// Applies the room override to player reserves, HUD and manual reloads.
    class MULTIPLAYER_API Ammunition
    {
    public:
        /// @param hooks Hook lifetime of this mod.
        /// @return Whether both the weapon and HUD decisions are available.
        bool Install(foundry::HookGroup& hooks);

        /// @param rule Current host selection or no value outside a room.
        void SetOverride(std::optional<bool> rule) noexcept;

    private:
        /// @return The effective player setting. Campaign delegates to the title.
        RuleMode PlayerRule() const noexcept;

        std::atomic<RuleMode> server = RuleMode::Campaign; ///< Override while a room is connected.
    };
}
