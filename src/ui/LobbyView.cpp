#include <multiplayer/ui/LobbyView.hpp>

#include <foundry/ui/MenuFont.hpp>
#include <foundry/ui/scene/CanvasScaler.hpp>
#include <foundry/ui/scene/Navigation.hpp>
#include <foundry/ui/scene/NodeTree.hpp>
#include <foundry/ui/scene/blueprints/ButtonPromptBlueprint.hpp>
#include <foundry/ui/scene/components/ButtonGlyph.hpp>
#include <foundry/ui/scene/components/Fill.hpp>
#include <foundry/ui/scene/components/Stack.hpp>
#include <foundry/ui/scene/components/Text.hpp>

#include <algorithm>

namespace multiplayer::ui
{
    namespace
    {
        using namespace foundry::ui::scene;
        using foundry::ui::screens::Shaded;
        using foundry::ui::screens::ShadedFromARGB;

        constexpr Colour Accent = ShadedFromARGB(0xFFFFD16E);    ///< Selected control.
        constexpr Colour Secondary = ShadedFromARGB(0xFF9DB4A7); ///< Subtitles.
        constexpr Colour Panel = ShadedFromARGB(0xD7121B18);     ///< Inactive row.
        constexpr Colour Active = ShadedFromARGB(0xEB39483B);    ///< Highlight.
        constexpr float Small = 14.f;                            ///< Section labels.
        constexpr float CaptionSize = 19.f;                      ///< Primary buttons.
        constexpr float EntrySize = 24.f;                        ///< Typed text.

        /// @param tree Owning scene.
        /// @param parent Layout container.
        /// @param name Inspector name.
        /// @param size Initial font size.
        /// @param align Horizontal alignment.
        /// @return Node carrying a line of BLACK menu text.
        NodeID Label(NodeTree& tree, NodeID parent, std::string_view name, float size, float align = 0.f)
        {
            const auto node = tree.Create(parent, name);
            tree.Add<Text>(node, Text{ .Size = size, .Tint = Shaded, .Align = { align, .5f }, .Font = foundry::ui::GetMenuFont().GetAddress(), .Capitals = true });
            return node;
        }

        /// @param token Key in the compact keyboard layout.
        /// @return Button caption.
        std::string KeyLabel(char token)
        {
            switch (token)
            {
            case '\r':
                return "OK";
            case '\b':
                return "DEL";
            case '\f':
                return "CLR";
            case ' ':
                return "SP";
            default:
                return std::string(1, token);
            }
        }
    }

    EntryPad EntryPad::For(EndpointEntry::Field field) noexcept
    {
        if (field == EndpointEntry::Field::Name)
            return { "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 \b\f<>\r", 6 };
        if (field == EndpointEntry::Field::Port)
            return { "123456789\f0\b<>\r", 3 };
        return { "123<456>789\b.0:\r", 4 };
    }

    LobbyView::LobbyView(NodeTree& nodes) :
        tree(nodes)
    {
        const auto root = tree.GetRoot();
        *tree.Edit<CanvasScaler>(root) = { .Reference = foundry::ui::screens::Stage, .FollowsUIScale = false };
        tree.Add<Fill>(tree.Create(root, "shade"), Fill{ .Tint = ShadedFromARGB(0xB007100E) });
        const auto content = tree.Create(root, "campaign");
        auto& area = tree.EditLayout(content);
        area.Maximum.X = 962.f;
        area.Align.X = .5f;
        area.Padding = { 32.f, 20.f, 32.f, 18.f };
        tree.Add<Stack>(content, Stack{});
        const auto strip = [&](std::string_view name, Length height, float gap)
        {
            const auto node = tree.Create(content, name);
            tree.EditLayout(node).Height = height;
            tree.Add<Stack>(node, Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = gap });
            return node;
        };
        const auto top = strip("header", Length::Fixed(58.f), 0.f);
        title = Label(tree, top, "title", 37.f);
        auto& caption = *tree.Edit<Text>(title);
        caption.Font = foundry::ui::GetBigFont().GetAddress();
        caption.Value = "MULTIPLAYER";
        region = Label(tree, top, "release", Small, 1.f);
        tree.Edit<Text>(region)->Tint = Secondary;
        const auto headers = strip("headings", Length::Fixed(30.f), 16.f);
        heading = Label(tree, headers, "commands", Small);
        status = Label(tree, headers, "status", Small);
        const auto body = strip("columns", Length::Fill(), 16.f);
        const auto list = tree.Create(body, "menu");
        tree.Add<Stack>(list, Stack{ .Spacing = 4.f });
        for (auto& row : rows)
        {
            row.Box = tree.Create(list, "row");
            tree.EditLayout(row.Box).Padding = { 12.f, 3.f, 12.f, 3.f };
            tree.Add<Fill>(row.Box, Fill{});
            tree.Add<Stack>(row.Box, Stack{});
            row.Label = Label(tree, row.Box, "action", CaptionSize);
            row.Value = Label(tree, row.Box, "value", EntrySize);
            const auto mark = [&](std::string_view name, Colour ink)
            {
                const auto node = tree.Create(row.Value, name);
                tree.EditTransform(node).Visible = false;
                tree.Add<Fill>(node, Fill{ .Tint = ink });
                tree.EditLayout(node).Align.Y = .5f;
                tree.EditLayout(node).Height = Length::Fixed(EntrySize);
            };
            mark("selection", ShadedFromARGB(0x52FFD16E));
            mark("caret", Accent);
        }
        const auto panel = tree.Create(body, "panel");
        details = tree.Create(panel, "details");
        tree.Add<Stack>(details, Stack{ .Spacing = 1.f });
        for (auto& line : info)
        {
            line.Box = tree.Create(details, "line");
            tree.EditLayout(line.Box).Padding = { 10.f, 1.f, 10.f, 1.f };
            tree.Add<Fill>(line.Box, Fill{ .Tint = Panel });
            tree.Add<Stack>(line.Box, Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = 6.f });
            line.Label = Label(tree, line.Box, "item", Small);
            line.Value = Label(tree, line.Box, "detail", Small, 1.f);
        }
        keypad = tree.Create(panel, "keypad");
        tree.Add<Stack>(keypad, Stack{ .Spacing = 3.f });
        for (std::size_t i = 0; i < keys.size(); ++i)
        {
            keyRows[i] = tree.Create(keypad, "keys");
            tree.Add<Stack>(keyRows[i], Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = 3.f });
            for (auto& key : keys[i])
            {
                key = tree.Create(keyRows[i], "key");
                tree.Add<Fill>(key, Fill{});
                Label(tree, key, "symbol", CaptionSize, .5f);
            }
        }

        hint = Label(tree, content, "hint", Small);
        tree.EditLayout(hint).Height = Length::Fixed(39.f);
        const auto footer = strip("footer", Length::Fixed(27.f), 22.f);
        for (std::size_t i = 0; i < prompts.size(); ++i)
        {
            ButtonPromptBlueprint prompt;
            prompt.Key = i ? "K:ENTER" : "K:ESCAPE";
            prompt.Button = i ? 0 : 1;
            prompt.Tint = Shaded;
            prompt.Size = Small;
            prompts[i] = prompt.Construct(tree, footer);
            tree.EditLayout(prompts[i]).Align.Y = .5f;
            tree.Edit<Text>(tree.Find(prompts[i], "label"))->Font = foundry::ui::GetMenuFont().GetAddress();
        }
    }

    void LobbyView::ShowPad(EntryPad pad, std::size_t selected)
    {
        columns = pad.Columns;
        for (std::size_t i = 0; i < keys.size(); ++i)
        {
            const bool shown = i * columns < pad.Keys.size();
            tree.EditTransform(keyRows[i]).Visible = shown;
            tree.EditLayout(keyRows[i]).Height = shown ? Length::Fill() : Length::Fixed(0.f);
            if (!shown)
                continue;
            for (std::size_t j = 0; j < keys[i].size(); ++j)
            {
                const auto key = keys[i][j];
                tree.EditTransform(key).Visible = j < columns;
                tree.EditLayout(key).Width = j < columns ? Length::Fill() : Length::Fixed(0.f);
                if (j >= columns)
                    continue;
                const auto position = i * columns + j;
                const auto token = pad.Keys[position];
                tree.Edit<Fill>(key)->Tint = selected == position ? Active : Panel;
                auto& text = *tree.Edit<Text>(tree.Find(key, "symbol"));
                text.Value = KeyLabel(token);
                text.Size = columns == 6 ? Small : CaptionSize;
                text.Tint = selected == position || token == '\r' ? Accent : Shaded;
            }
        }
    }

    void LobbyView::Show(const LobbyPanel& panel, const std::optional<EndpointEntry>& draft, std::size_t key)
    {
        const auto set = [&](NodeID node, const std::string& value, Colour tint)
        {
            auto& text = *tree.Edit<Text>(node);
            text.Value = value;
            text.Tint = tint;
        };
        set(heading, panel.Title, Secondary);
        set(status, panel.Status, Secondary);
        set(region, panel.Region, Secondary);
        set(hint, panel.Hint, panel.Alert ? Accent : Secondary);
        first = panel.First;
        visible = panel.Count;
        if (field)
        {
            tree.EditTransform(caret).Visible = false;
            tree.EditTransform(selection).Visible = false;
            field = {};
        }
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const auto& line = rows[i];
            tree.EditTransform(line.Box).Visible = i < visible;
            if (i >= visible)
                continue;
            const auto& row = panel.Rows[i];
            const bool active = panel.Selected == i + first;
            const bool editing = active && draft;
            auto& layout = tree.EditLayout(line.Box);
            layout.Height = Length::Fixed(row.Field ? 66.f : visible > 5 ? 39.f
                                                                         : 46.f);
            tree.Edit<Fill>(line.Box)->Tint = active ? Active : Panel;
            tree.Edit<Stack>(line.Box)->Direction = row.Field ? Stack::Axis::Vertical : Stack::Axis::Horizontal;
            auto& label = tree.EditLayout(line.Label);
            label.Height = row.Field ? Length::Fixed(23.f) : Length::Fill();
            label.Width = Length::Fill();
            tree.EditLayout(line.Value).Width = row.Field ? Length::Fill() : row.Value.empty() ? Length::Fixed(0.f)
                                                                                               : Length::Fraction(panel.CompactValues ? .36f : .55f);
            tree.Edit<Text>(line.Value)->Size = row.Field ? EntrySize : Small;
            tree.Edit<Text>(line.Value)->Align.X = row.Field ? 0.f : 1.f;
            set(line.Label, row.Label, !row.Enabled ? Secondary : active  ? Accent
                                                              : row.Field ? Secondary
                                                                          : Shaded);
            set(line.Value, editing ? std::string(draft->Text()) : row.Value, row.Enabled ? Shaded : Secondary);
            if (editing)
            {
                field = line.Value;
                cursor = draft->Cursor();
                anchor = draft->Anchor();
                caret = tree.Find(field, "caret");
                selection = tree.Find(field, "selection");
                elapsed = 0.f;
            }
        }
        tree.EditTransform(details).Visible = !draft;
        tree.EditTransform(keypad).Visible = draft.has_value();
        if (draft)
            ShowPad(EntryPad::For(draft->GetField()), key);
        else
        {
            columns = 0;
            for (std::size_t i = 0; i < info.size(); ++i)
            {
                const auto& line = info[i];
                const auto& row = panel.Details[i];
                const bool local = panel.Local == i;
                tree.EditTransform(line.Box).Visible = !row.Label.empty();
                tree.EditLayout(line.Box).Height = panel.Roster ? Length::Fill() : Length::Fixed(42.f);
                tree.EditLayout(line.Label).Width = Length::Fraction(panel.Roster ? .6f : .36f);
                tree.Edit<Fill>(line.Box)->Tint = local ? Active : Panel;
                set(line.Label, row.Label, local ? Accent : panel.Roster && row.Enabled ? Shaded
                                                                                        : Secondary);
                set(line.Value, row.Value, panel.Roster ? Secondary : Shaded);
            }
        }
        const bool editable = panel.Selected >= first && panel.Selected - first < visible && panel.Rows[panel.Selected - first].Field;
        tree.Edit<ButtonGlyph>(tree.Find(prompts[1], "glyph"))->Button = draft ? 12 : 0;
        set(tree.Find(prompts[0], "label"), draft ? "CANCEL" : "BACK", Shaded);
        tree.EditTransform(prompts[1]).Visible = !panel.CompactValues || panel.Rows[0].Enabled;
        set(tree.Find(prompts[1], "label"), panel.CompactValues ? "CHANGE" : draft  ? "APPLY"
                                                                         : editable ? "EDIT"
                                                                                    : "SELECT",
            Shaded);
        changed = true;
    }

    void LobbyView::Fit(NodeID node, float size)
    {
        const auto span = tree.Slot(node).Width;
        if (span <= 0.f)
            return;
        auto& text = *tree.Edit<Text>(node);
        const float length = tree.GetSurface().Text->Width(text.Value, size, text.Font);
        text.Size = length > span ? size * span / length : size;
    }

    float LobbyView::Offset(std::size_t position) const
    {
        const auto& text = *tree.GetComponent<Text>(field);
        return tree.GetSurface().Text->Width(std::string_view(text.Value).substr(0, position), text.Size, text.Font);
    }

    void LobbyView::FitEntry()
    {
        const auto x = Offset(cursor);
        const auto other = Offset(anchor);
        auto& highlight = tree.EditLayout(selection);
        highlight.Margin.Left = std::min(x, other);
        highlight.Width = Length::Fixed(std::max(x, other) - highlight.Margin.Left);
        tree.EditTransform(selection).Visible = cursor != anchor;
        auto& bar = tree.EditLayout(caret);
        bar.Margin.Left = std::max(0.f, std::min(x, tree.Slot(field).Width - 1.5f));
        bar.Width = Length::Fixed(1.5f);
    }

    void LobbyView::Update(float delta)
    {
        if (field)
        {
            elapsed += delta;
            if (elapsed >= 1.f)
                elapsed = 0.f;
            const bool shown = elapsed < .6f;
            if (tree.GetTransform(caret).Visible != shown)
                tree.EditTransform(caret).Visible = shown;
        }
        const float span = tree.Slot(heading).Width;
        if (span <= 0.f || !tree.GetSurface().Text || (!changed && width == span))
            return;
        width = span;
        changed = false;
        Fit(title, 37.f);
        Fit(status, Small);
        Fit(heading, Small);
        Fit(hint, Small);
        for (std::size_t i = 0; i < visible; ++i)
        {
            const auto& row = rows[i];
            const bool twoLines = tree.GetComponent<Stack>(row.Box)->Direction == Stack::Axis::Vertical;
            Fit(row.Label, twoLines ? Small : CaptionSize);
            Fit(row.Value, twoLines ? EntrySize : Small);
        }
        if (field)
            FitEntry();
        else
            for (const auto& line : info)
            {
                Fit(line.Label, Small);
                Fit(line.Value, Small);
            }
    }

    LobbyTarget LobbyView::TargetAt(Point point, std::size_t& index) const
    {
        for (std::size_t i = 0; i < prompts.size(); ++i)
            if (HitTest(tree, prompts[i], point))
                return i ? LobbyTarget::Confirm : LobbyTarget::Back;
        for (std::size_t i = 0; i < visible; ++i)
            if (HitTest(tree, rows[i].Box, point))
            {
                index = first + i;
                return LobbyTarget::Row;
            }
        if (columns && HitTest(tree, keypad, point))
            for (std::size_t i = 0; i < keys.size(); ++i)
                for (std::size_t j = 0; j < columns; ++j)
                    if (HitTest(tree, keys[i][j], point))
                    {
                        index = i * columns + j;
                        return LobbyTarget::Key;
                    }
        return LobbyTarget::None;
    }

    std::size_t LobbyView::GetPosition(Point point) const
    {
        Affine inverse;
        if (!field || !tree.GetSurface().Text || !tree.World(field).Invert(inverse))
            return cursor;
        const auto x = inverse.Apply(point).X;
        const auto length = tree.GetComponent<Text>(field)->Value.size();
        float last = 0.f;
        for (std::size_t i = 0; i < length; ++i)
        {
            const float next = Offset(i + 1);
            if (x < (last + next) * .5f)
                return i;
            last = next;
        }
        return length;
    }
}
