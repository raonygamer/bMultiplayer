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
        /// @param suppressed Suppressor fitted to this particular weapon.
        /// @param carrier Remote player whose resident model should be used, without requesting disc resources.
        /// @return Guest texture header, zero when the model is unavailable.
        std::uint32_t Get(campaign::Item item, bool suppressed = false, const black::Character* carrier = nullptr);

    private:
        /// Normal and bonus model sets, with and without a suppressor. These immutable icons
        /// contain no references to streaming geometry when the mission or unit changes.
        std::array<std::uint32_t, 4 * campaign::Inventory::WeaponCount + campaign::Inventory::AmmoCount + 2> textures = {};
    };
}
