#include <multiplayer/ui/InventoryScene.hpp>

#include <foundry/ui/MenuFont.hpp>
#include <foundry/ui/scene/CanvasScaler.hpp>
#include <foundry/ui/scene/Navigation.hpp>
#include <foundry/ui/scene/NodeTree.hpp>
#include <foundry/ui/scene/blueprints/ButtonPromptBlueprint.hpp>
#include <foundry/ui/scene/components/Fill.hpp>
#include <foundry/ui/scene/components/Image.hpp>
#include <foundry/ui/scene/components/Stack.hpp>
#include <foundry/ui/scene/components/Text.hpp>
#include <foundry/ui/screens/MovieStage.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace multiplayer::ui
{
    using namespace foundry::ui::scene;

    namespace
    {
        using campaign::ItemKind;
        using foundry::ui::screens::Shaded;
        using foundry::ui::screens::ShadedFromARGB;
        constexpr auto Brass = ShadedFromARGB(0xFFFFD06B); ///< Active selection.
        constexpr auto Pale = ShadedFromARGB(0xFF9AB7A7);  ///< Secondary information.

        /// @param tree Scene hierarchy.
        /// @param parent Slot or header.
        /// @param size Menu font size.
        /// @param right Align counts to the trailing edge.
        /// @return New caption.
        NodeID Label(NodeTree& tree, NodeID parent, float size, bool right = false)
        {
            const auto id = tree.Create(parent, "caption");
            tree.Add<Text>(id, Text{ .Size = size, .Tint = Shaded, .Align = { right ? 1.f : 0.f, .5f }, .Font = foundry::ui::GetMenuFont().GetAddress(), .Capitals = true });
            return id;
        }

        /// @param item Item whose slot is displayed.
        /// @return Short label above the model.
        std::string_view Type(const campaign::Item& item) noexcept
        {
            switch (item.Kind)
            {
            case ItemKind::Weapon:
                return item.Equipped ? "IN HAND" : "SECONDARY";
            case ItemKind::Kit:
                return "MEDICAL";
            case ItemKind::Ammo:
                return item.ID == 7 ? "EXPLOSIVES" : "RESERVE";
            case ItemKind::Suppressor:
                return item.Equipped ? "FITTED" : "ATTACHMENT";
            }
            return {};
        }
    }

    InventoryScene::InventoryScene(ItemArt& cache, const campaign::Inventory& inventory) :
        art(cache),
        contents(inventory)
    {
        SetLayer(SceneLayer::Overlay);
        SetModal(true);
        SetInteractive(true);
        auto& tree = GetNodes();
        const auto root = tree.GetRoot();
        *tree.Edit<CanvasScaler>(root) = { .Reference = foundry::ui::screens::Stage, .FollowsUIScale = false };
        tree.Add<Fill>(tree.Create(root, "shade"), Fill{ .Tint = ShadedFromARGB(0xB3070D0B) });
        const auto body = tree.Create(root, "inventory");
        auto& area = tree.EditLayout(body);
        area.Maximum.X = 970.f;
        area.Align.X = .5f;
        area.Padding = { 36.f, 20.f, 36.f, 20.f };
        tree.Add<Stack>(body, Stack{ .Spacing = 7.f });
        const auto line = [&](NodeID parent, Length height, float space)
        {
            const auto id = tree.Create(parent, "row");
            tree.EditLayout(id).Height = height;
            tree.Add<Stack>(id, Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = space });
            return id;
        };
        const auto top = line(body, Length::Fixed(53.f), 10.f);
        const auto title = Label(tree, top, 38.f);
        auto& heading = *tree.Edit<Text>(title);
        heading.Font = foundry::ui::GetBigFont().GetAddress();
        heading.Value = "INVENTORY";
        for (std::size_t i = 0; i < Lines; ++i)
        {
            const auto row = line(body, Length::Fill(), 7.f);
            for (std::size_t j = 0; j < Columns; ++j)
            {
                auto& card = cards[i * Columns + j];
                card.Box = tree.Create(row, "slot");
                tree.Add<Fill>(card.Box, Fill{});
                tree.Add<Stack>(card.Box, Stack{});
                card.Stripe = tree.Create(card.Box, "selection");
                tree.EditLayout(card.Stripe).Height = Length::Fixed(2.f);
                tree.Add<Fill>(card.Stripe, Fill{ .Tint = Brass });
                const auto panel = tree.Create(card.Box, "contents");
                tree.EditLayout(panel).Padding = { 12.f, 5.f, 12.f, 7.f };
                tree.Add<Stack>(panel, Stack{});
                const auto info = line(panel, Length::Fixed(20.f), 0);
                card.State = Label(tree, info, 12.f);
                card.Count = Label(tree, info, 17.f, true);
                tree.EditLayout(card.Count).Width = Length::Fixed(52.f);
                card.Art = tree.Create(panel, "model");
                tree.Add<Image>(card.Art, Image{ .Natural = { 256.f, 128.f }, .Fit = Image::Scaling::Contain, .Tint = Shaded });
                card.Name = Label(tree, panel, 17.f);
                tree.EditLayout(card.Name).Height = Length::Fixed(24.f);
            }
        }
        const auto summary = line(body, Length::Fixed(25.f), 10.f);
        detail = Label(tree, summary, 15.f);
        page = Label(tree, summary, 15.f, true);
        tree.EditLayout(page).Width = Length::Fixed(108.f);
        tree.Edit<Text>(page)->Tint = Pale;
        const auto footer = line(body, Length::Fixed(28.f), 24.f);
        for (std::size_t i = 0; i < prompts.size(); ++i)
        {
            auto button = i ? ButtonPromptBlueprint::Confirm("DROP") : ButtonPromptBlueprint::Back("BACK");
            button.Size = 15.f;
            button.Tint = Shaded;
            prompts[i] = button.Construct(tree, footer);
            tree.EditLayout(prompts[i]).Align.Y = .5f;
            tree.Edit<Text>(tree.Find(prompts[i], "label"))->Font = foundry::ui::GetMenuFont().GetAddress();
        }
        Refresh();
    }

    void InventoryScene::Sync(const campaign::Inventory& inventory, std::string_view feedback)
    {
        if (contents == inventory && feedback == status)
            return;
        contents = inventory;
        status = feedback;
        selected = contents.Count ? std::min(selected, contents.Count - 1) : 0;
        Refresh();
    }

    std::optional<campaign::Item> InventoryScene::TakeDrop() noexcept
    {
        return std::exchange(request, std::nullopt);
    }

    void InventoryScene::Refresh()
    {
        auto& tree = GetNodes();
        if (selected < first)
            first = selected / Columns * Columns;
        if (selected >= first + cards.size())
            first = (selected / Columns + 1 - Lines) * Columns;
        const auto rows = (contents.Count + Columns - 1) / Columns;
        first = std::min(first, rows > Lines ? (rows - Lines) * Columns : 0);
        tree.Edit<Text>(page)->Value = std::format("{:02}  /  {:02}", contents.Count ? selected + 1 : 0, contents.Count);
        for (std::size_t i = 0; i < cards.size(); ++i)
        {
            const auto& card = cards[i];
            const auto index = first + i;
            tree.EditTransform(card.Box).Visible = index < contents.Count;
            if (index >= contents.Count)
                continue;
            const auto& item = contents.Items[index];
            const bool focus = index == selected;
            tree.Edit<Fill>(card.Box)->Tint = ShadedFromARGB(focus ? 0xEF244437 : 0xDD0B1714);
            tree.EditTransform(card.Stripe).Visible = focus;
            auto& name = *tree.Edit<Text>(card.Name);
            name.Value = item.Kind == ItemKind::Suppressor ? "SUPPRESSOR" : item.Name();
            name.Tint = focus ? Brass : Shaded;
            auto& state = *tree.Edit<Text>(card.State);
            state.Value = item.Kind == ItemKind::Weapon && index > 1 ? "STOWED" : Type(item);
            state.Tint = focus ? Brass : Pale;
            tree.Edit<Text>(card.Count)->Value = std::to_string(item.Amount);
            tree.Edit<Image>(card.Art)->ID = art.Get(item);
        }
        std::string text;
        if (contents.Count)
        {
            const auto item = contents.Items[selected];
            if (item.Kind == ItemKind::Weapon)
                text = std::format("{}   /   {} ROUNDS LOADED", item.Name(), item.Amount);
            else if (item.Kind == ItemKind::Suppressor)
                text = std::format("{} SUPPRESSOR", item.Name());
            else
                text = std::format("{}   /   {} CARRIED", item.Name(), item.Amount);
        }
        tree.Edit<Text>(detail)->Value = status.empty() ? std::string_view(text) : status;
    }

    void InventoryScene::Update(const FrameTime&, SceneInput& input)
    {
        auto& tree = GetNodes();
        bool accept = input.Pressed(MenuAction::Confirm);
        bool back = input.Pressed(MenuAction::Back) || input.Pressed(MenuAction::Start);
        auto next = selected;
        if (const auto p = input.GetPointer(); p && (input.IsPointerMoved() || input.IsClicked()))
        {
            for (std::size_t i = 0; i < cards.size() && first + i < contents.Count; ++i)
                if (HitTest(tree, cards[i].Box, *p))
                {
                    next = first + i;
                    accept |= input.IsClicked();
                }
            if (input.IsClicked())
            {
                back |= HitTest(tree, prompts[0], *p);
                accept |= HitTest(tree, prompts[1], *p);
            }
        }
        if (contents.Count)
        {
            if (input.Pressed(MenuAction::Right))
                next = (next + 1) % contents.Count;
            if (input.Pressed(MenuAction::Left))
                next = (next + contents.Count - 1) % contents.Count;
            if (input.Pressed(MenuAction::Down) || input.GetWheel() < 0)
                next = next + Columns < contents.Count ? next + Columns : next % Columns;
            if (input.Pressed(MenuAction::Up) || input.GetWheel() > 0)
                next = next >= Columns ? next - Columns : next + (contents.Count - 1 - next) / Columns * Columns;
            if (next != selected)
            {
                selected = next;
                Refresh();
            }
            if (accept && !back)
                request = contents.Items[selected];
        }
        input.ConsumeAll();
        if (back)
            Close();
    }
}
