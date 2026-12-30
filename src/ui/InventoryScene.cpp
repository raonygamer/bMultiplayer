#include <multiplayer/ui/InventoryScene.hpp>

#include <foundry/interface/MenuTiming.hpp>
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
        constexpr auto Pale = ShadedFromARGB(0xFFB3BAAE);  ///< Secondary information.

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

        /// @param card Stack in the current mission catalog.
        /// @param index Position in the carried equipment list.
        /// @return Heading above its count.
        std::string_view Type(const campaign::InventoryEntry& card, std::size_t index) noexcept
        {
            const auto& item = card.Held;
            switch (item.Kind)
            {
            case ItemKind::Weapon:
                if (item.Equipped)
                    return "IN HAND";
                return index == 1 ? "SECONDARY" : "STOWED";
            case ItemKind::Kit:
                return "MEDICAL";
            case ItemKind::Ammo:
                return item.ID == 7 ? "EXPLOSIVES" : "RESERVE";
            case ItemKind::Suppressor:
                return "SUPPRESSOR";
            }
            return {};
        }

        /// @param entry Current live quantity and server offer.
        /// @return Precise transfer cost or current restriction.
        std::string Details(const campaign::InventoryEntry& entry)
        {
            const auto& item = entry.Held;
            if (!entry.Offer)
            {
                if (item.Kind == ItemKind::Suppressor)
                    return item.Equipped ? "DETACH SUPPRESSOR FIRST" : "THIS SUPPRESSOR CANNOT BE DROPPED";
                if (item.Kind == ItemKind::Weapon)
                    return "WEAPON CANNOT BE DROPPED";
                return "UNAVAILABLE IN THIS AREA";
            }
            switch (item.Kind)
            {
            case ItemKind::Weapon:
                return std::format("{} LOADED   /   {} IN RESERVE{}", item.Amount, entry.Reserve, entry.Suppressed ? "   /   SUPPRESSED" : "");
            case ItemKind::Ammo:
            case ItemKind::Kit:
                return std::format("DROP {}   /   {} LEFT", *entry.Offer, item.Amount - *entry.Offer);
            case ItemKind::Suppressor:
                return std::format("FITS   /   {}", item.Name());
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
        tree.Add<Fill>(tree.Create(root, "shade"), Fill{ .Tint = ShadedFromARGB(0xCA0A0C0B) });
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
        tree.Add<Fill>(top, Fill{ .Tint = ShadedFromARGB(0xFF101513) });
        tree.EditLayout(top).Padding = { 12.f, 1.f, 12.f, 1.f };
        const auto title = Label(tree, top, 36.f);
        auto& heading = *tree.Edit<Text>(title);
        heading.Font = foundry::ui::GetBigFont().GetAddress();
        heading.Value = "INVENTORY";
        page = Label(tree, top, 17.f, true);
        tree.EditLayout(page).Width = Length::Fixed(120.f);
        tree.Edit<Text>(page)->Tint = Brass;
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
                tree.EditLayout(card.Stripe).Height = Length::Fixed(3.f);
                tree.Add<Fill>(card.Stripe, Fill{ .Tint = Brass });
                const auto panel = tree.Create(card.Box, "contents");
                tree.EditLayout(panel).Padding = { 12.f, 5.f, 12.f, 8.f };
                tree.Add<Stack>(panel, Stack{});
                const auto info = line(panel, Length::Fixed(20.f), 0);
                card.State = Label(tree, info, 12.f);
                card.Count = Label(tree, info, 15.f, true);
                tree.EditLayout(card.Count).Width = Length::Fixed(92.f);
                card.Art = tree.Create(panel, "model");
                tree.Add<Image>(card.Art, Image{ .Natural = { 256.f, 128.f }, .Fit = Image::Scaling::Contain, .Tint = Shaded });
                card.Name = Label(tree, panel, 17.f);
                tree.EditLayout(card.Name).Height = Length::Fixed(25.f);
                card.Magazine = tree.Create(panel, "magazine");
                tree.EditLayout(card.Magazine).Height = Length::Fixed(3.f);
                tree.Add<Fill>(card.Magazine, Fill{ .Tint = ShadedFromARGB(0xFF363D37) });
                card.Level = tree.Create(card.Magazine, "rounds");
                tree.Add<Fill>(card.Level, Fill{ .Tint = Brass });
            }
        }
        const auto summary = line(body, Length::Fixed(30.f), 10.f);
        tree.Add<Fill>(summary, Fill{ .Tint = ShadedFromARGB(0xF3090B09) });
        tree.EditLayout(summary).Padding = { 12.f, 1.f, 12.f, 1.f };
        detail = Label(tree, summary, 15.f);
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
        const auto follow = inventory.Follow(contents, selected);
        if (follow != selected)
            focusTime = 0.f;
        selected = follow;
        contents = inventory;
        status = feedback;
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
            const auto& entry = contents.Items[index];
            const auto& item = entry.Held;
            const bool focus = index == selected;
            tree.Edit<Fill>(card.Box)->Tint = ShadedFromARGB(focus ? 0xFA36382A : 0xE6121715);
            tree.EditTransform(card.Stripe).Visible = focus;
            auto& name = *tree.Edit<Text>(card.Name);
            name.Value = item.Name();
            name.Tint = focus ? Brass : Shaded;
            auto& state = *tree.Edit<Text>(card.State);
            state.Value = Type(entry, index);
            state.Tint = focus ? Brass : Pale;
            auto& count = *tree.Edit<Text>(card.Count);
            count.Tint = Shaded;
            if (entry.Magazine)
            {
                count.Value = std::format("{} / {}", item.Amount, entry.Magazine);
                tree.EditLayout(card.Level).Width = Length::Fraction(std::min(1.f, static_cast<float>(item.Amount) / entry.Magazine));
                tree.Edit<Fill>(card.Level)->Tint = focus ? Brass : Pale;
            }
            else if (item.Kind == ItemKind::Suppressor)
            {
                count.Value = item.Equipped ? "FITTED" : entry.Offer ? "SPARE"
                                                                     : "HELD";
                count.Tint = item.Equipped ? Brass : Pale;
            }
            else
                count.Value = std::format("X {}", item.Amount);
            tree.EditTransform(card.Magazine).Visible = entry.Magazine != 0;
            tree.Edit<Image>(card.Art)->ID = art.Get(item, entry.Suppressed);
            tree.EditTransform(card.Art).Scale = { 1.f, 1.f };
        }
        const auto* current = contents.Count ? &contents.Items[selected] : nullptr;
        auto& caption = *tree.Edit<Text>(detail);
        const bool available = current && current->Offer.has_value();
        tree.EditTransform(prompts[1]).Opacity = available ? 1.f : .36f;
        caption.Tint = available || !status.empty() ? Shaded : Pale;
        if (!status.empty())
            caption.Value = status;
        else if (current)
            caption.Value = Details(*current);
        else
            caption.Value = "NO ITEMS";
    }

    void InventoryScene::Update(const FrameTime& time, SceneInput& input)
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
                focusTime = 0.f;
                Refresh();
            }
            const auto& current = contents.Items[selected];
            if (accept && !back && current.Offer)
                request = current.Held;
            if (foundry::interface::MenuTiming::HasAnimations())
            {
                constexpr float Duration = .13f;
                focusTime = std::min(Duration, focusTime + time.Delta);
                const float remaining = 1.f - focusTime / Duration;
                const float scale = 1.045f - .045f * remaining * remaining;
                tree.EditTransform(cards[selected - first].Art).Scale = { scale, scale };
            }
        }
        input.ConsumeAll();
        if (back)
            Close();
    }
}
