#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Inventory.hpp>

namespace multiplayer::ui
{
    /// Immutable icons made on first use from the current game's resident pickup meshes.
    class MULTIPLAYER_API ItemArt
    {
    public:
        /// @param item Carried item whose world mesh should be shown.
        /// @return Guest texture header, zero when the model is unavailable.
        std::uint32_t Get(campaign::Item item);

    private:
        /// One texture for each weapon and ammo type plus the shared kit and suppressor.
        std::array<std::uint32_t, campaign::Inventory::WeaponCount + campaign::Inventory::AmmoCount + 2> textures = {};
    };
}
