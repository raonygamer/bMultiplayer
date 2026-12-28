#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/ui/ItemArt.hpp>

#include <foundry/ui/scene/Scene.hpp>

#include <optional>

namespace multiplayer::ui
{
    /// Controller, keyboard and mouse view of the local player's carried items.
    class MULTIPLAYER_API InventoryScene final : public foundry::ui::scene::Scene
    {
    public:
        /// @param cache Immutable item renders, shared between visits.
        /// @param inventory Snapshot taken on the title thread.
        InventoryScene(ItemArt& cache, const campaign::Inventory& inventory);

        /// @param inventory Current player inventory after gameplay has stepped.
        /// @param feedback Short transfer status owned by the campaign service.
        void Sync(const campaign::Inventory& inventory, std::string_view feedback);

        /// @return One confirmation for the title thread, including the quantity visible when pressed.
        std::optional<campaign::Item> TakeDrop() noexcept;

    private:
        using NodeID = foundry::ui::scene::NodeID; ///< Handle of an inventory scene element.
        static constexpr std::size_t Columns = 3;  ///< Slots per row.
        static constexpr std::size_t Lines = 2;    ///< Rows visible at once.

        /// Components of one item slot.
        struct Card
        {
            NodeID Box;      ///< Pointer hit area.
            NodeID Stripe;   ///< Selection bar.
            NodeID Magazine; ///< Quantity bar for the live capacity.
            NodeID Level;    ///< Loaded portion of the magazine.
            NodeID Name;     ///< Item name.
            NodeID Count;    ///< Rounds or units.
            NodeID Art;      ///< Shaded world model.
            NodeID State;    ///< Slot assignment.
        };

        /// @param time Frame elapsed since the last input.
        /// @param input Captured page commands.
        void Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input) override;
        /// Update the visible slots after a selection or inventory change.
        void Refresh();

        ItemArt& art;                                 ///< Owned by the campaign.
        campaign::Inventory contents;                 ///< Last displayed inventory.
        std::array<Card, Columns * Lines> cards = {}; ///< Fixed number of visible cells.
        std::array<NodeID, 2> prompts = {};           ///< Back and Drop.
        NodeID page;                                  ///< Current entry and total.
        std::string_view status;                      ///< Current transfer result.
        float focusTime = 0;                          ///< Seconds into the selected model's short raise.
        NodeID detail;                                ///< Description of the selected stack.
        std::size_t first = 0;                        ///< First visible item.
        std::size_t selected = 0;                     ///< Focus in contents.
        std::optional<campaign::Item> request;        ///< Immutable selection until the title accepts it.
    };
}
