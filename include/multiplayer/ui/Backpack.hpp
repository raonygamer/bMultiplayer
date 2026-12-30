#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/ui/InventoryScene.hpp>

#include <foundry/input/controls/ModAction.hpp>

namespace multiplayer::ui
{
    /// Routes both shortcuts and the native inventory to the same drop operation.
    class MULTIPLAYER_API Backpack
    {
    public:
        /// Register the co-op controls before bFoundry builds its input pages.
        Backpack();
        /// Close the page before releasing the model cache.
        ~Backpack();

        /// @param enabled Whether this frame accepts inventory actions.
        /// @param feedback Last response from the transfer service.
        /// @return One requested item to drop, or none.
        std::optional<campaign::Item> Update(bool enabled, std::string_view feedback);

        /// @return Whether inventory owns the user's input.
        bool Visible() const noexcept
        {
            return page != nullptr;
        }

        /// @return The same title-lifetime icon cache used by the squad markers.
        ItemArt& GetArt() noexcept
        {
            return art;
        }

    private:
        foundry::input::ModAction inventory; ///< Rebindable backpack key.
        foundry::input::ModAction drop;      ///< Direct weapon drop.
        ItemArt art;                         ///< Rendered once per distinct model.
        InventoryScene* page = nullptr;      ///< Owned by the scene stack.
        bool opened = false;                 ///< Previous inventory shortcut level.
        bool pressed = false;                ///< Previous direct drop level.
    };
}
