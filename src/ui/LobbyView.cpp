#include <multiplayer/ui/LobbyView.hpp>

#include <foundry/interface/MenuTiming.hpp>
#include <foundry/ui/MenuFont.hpp>
#include <foundry/ui/scene/CanvasScaler.hpp>
#include <foundry/ui/scene/Navigation.hpp>
#include <foundry/ui/scene/NodeTree.hpp>
#include <foundry/ui/scene/Painter.hpp>
#include <foundry/ui/scene/blueprints/ButtonPromptBlueprint.hpp>
#include <foundry/ui/scene/components/ButtonSelector.hpp>
#include <foundry/ui/scene/components/Fill.hpp>
#include <foundry/ui/scene/components/Stack.hpp>
#include <foundry/ui/scene/components/Text.hpp>
#include <multiplayer/radio/VoiceGate.hpp>

#include <algorithm>

namespace multiplayer::ui
{
    namespace
    {
        using namespace foundry::ui::scene;
        using foundry::ui::screens::Shaded;
        using foundry::ui::screens::ShadedFromARGB;

        constexpr Colour Secondary = ShadedFromARGB(0xFF86A68F); ///< Native unselected menu text.
        constexpr Colour Panel = ShadedFromARGB(0x60000000);     ///< Keyboard only.
        constexpr Colour Active = ShadedFromARGB(0xBC375346);    ///< Focused virtual key.
        constexpr float Small = 11.5f;                           ///< Context text.
        constexpr float CaptionSize = 12.f;                      ///< Menu button lettering.
        constexpr float EntrySize = 14.f;                        ///< Typed text.
        constexpr float Pitch = 21.f;                            ///< Touch and controller target including vertical breathing room.

        /// A single segmented gain control shared by pointer and controller.
        struct LevelMeter
        {
            int Percent = 0;      ///< Gain relative to the default voice level.
            Colour Tint = Shaded; ///< Inherits the button's focus.

            /// @param painter Recorder local to the meter.
            /// @param size Allocated slider box.
            void Draw(Painter& painter, Point size) const
            {
                constexpr int Count = radio::PlayerVolume::Maximum / 10;
                const float step = size.X / Count;
                for (int i = 0; i < Count; ++i)
                    painter.Rectangle({ step * i, 0, step - 1.f, size.Y }, i * 10 < Percent ? Tint : Faded(Tint, .28f));
            }
        };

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

    LobbyView::LobbyView(NodeTree& nodes, bool mission) :
        tree(nodes),
        inMission(mission)
    {
        const auto root = tree.GetRoot();
        *tree.Edit<CanvasScaler>(root) = { .Reference = foundry::ui::screens::Stage, .FollowsUIScale = false };
        tree.Add<Fill>(tree.Create(root, "shade"), Fill{ .Tint = ShadedFromARGB(inMission ? 0xDA091210 : 0xA3091210) });
        const auto content = tree.Create(root, "multiplayer");
        auto& screen = tree.EditLayout(content);
        screen.Maximum.X = 1040.f;
        screen.Align.X = .5f;
        screen.Padding = { 30.f, 18.f, 30.f, 14.f };
        tree.Add<Stack>(content, Stack{});
        const auto top = tree.Create(content, "header");
        tree.EditLayout(top).Height = Length::Fixed(56.f);
        tree.Add<Stack>(top, Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = 12.f });
        const auto title = Label(tree, top, "title", 30.f);
        tree.Edit<Text>(title)->Font = foundry::ui::GetBigFont().GetAddress();
        tree.Edit<Text>(title)->Value = "MULTIPLAYER";
        tree.EditLayout(title).Width = Length::Fit();
        heading = Label(tree, top, "page", CaptionSize, .5f);
        status = Label(tree, top, "status", Small, 1.f);
        tree.EditLayout(status).Width = Length::Fraction(.27f);
        const auto body = tree.Create(content, "body");
        tree.EditLayout(body).Padding = { 0.f, 12.f, 0.f, 0.f };
        tree.Add<Stack>(body, Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = 42.f });
        section = tree.Create(body, "controls");
        tree.Add<Stack>(section, Stack{});
        for (auto& row : rows)
        {
            row.Box = tree.Create(section, "row");
            auto& layout = tree.EditLayout(row.Box);
            layout.Padding = { 8.f, 0.f, 8.f, 0.f };
            tree.Add<ButtonSelector>(row.Box, ButtonSelector{ .Movie = ButtonSelector::Clip::Menu, .Frame = 0.f, .Lines = Shaded, .BoxWidth = {}, .BoxLeft = {}, .BarWidth = 2.f });
            tree.Add<Stack>(row.Box, Stack{ .Direction = Stack::Axis::Horizontal });
            row.Label = Label(tree, row.Box, "action", CaptionSize);
            if (!meter)
            {
                meter = tree.Create(row.Box, "volume");
                tree.EditLayout(meter).Align.Y = .5f;
                tree.Add<LevelMeter>(meter, LevelMeter{});
            }
            row.Value = Label(tree, row.Box, "value", CaptionSize, 1.f);
            const auto mark = [&](std::string_view name, Colour ink)
            {
                const auto node = tree.Create(row.Value, name);
                tree.EditTransform(node).Visible = false;
                tree.Add<Fill>(node, Fill{ .Tint = ink });
                tree.EditLayout(node).Align.Y = .5f;
                tree.EditLayout(node).Height = Length::Fixed(EntrySize);
            };
            mark("selection", ShadedFromARGB(0x668BAF97));
            mark("caret", Shaded);
        }
        const auto panel = tree.Create(body, "information");
        details = tree.Create(panel, "items");
        tree.EditLayout(details).Height = Length::Fit();
        tree.Add<Stack>(details, Stack{});
        for (auto& line : info)
        {
            line.Box = tree.Create(details, "line");
            tree.Add<Stack>(line.Box, Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = 6.f });
            line.Label = Label(tree, line.Box, "item", Small);
            line.Value = Label(tree, line.Box, "detail", Small, 1.f);
        }
        keypad = tree.Create(panel, "keypad");
        tree.EditLayout(keypad).Height = Length::Fixed(0.f);
        tree.EditLayout(keypad).Width = Length::Fixed(258.f);
        tree.Add<Stack>(keypad, Stack{ .Spacing = 2.f });
        for (std::size_t i = 0; i < keys.size(); ++i)
        {
            keyRows[i] = tree.Create(keypad, "keys");
            tree.Add<Stack>(keyRows[i], Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = 2.f });
            for (auto& key : keys[i])
            {
                key = tree.Create(keyRows[i], "key");
                tree.Add<Fill>(key, Fill{});
                Label(tree, key, "symbol", CaptionSize, .5f);
            }
        }
        hint = Label(tree, content, "hint", Small);
        tree.EditLayout(hint).Height = Length::Fixed(24.f);
        const auto footer = tree.Create(content, "commands");
        tree.EditLayout(footer).Height = Length::Fixed(28.f);
        tree.Add<Stack>(footer, Stack{ .Direction = Stack::Axis::Horizontal, .Spacing = 24.f });
        const auto prompt = [&](ButtonPromptBlueprint button)
        {
            button.Tint = Shaded;
            button.Size = 12.f;
            const auto node = button.Construct(tree, footer);
            tree.EditLayout(node).Align.Y = .5f;
            tree.Edit<Text>(tree.Find(node, "label"))->Font = foundry::ui::GetMenuFont().GetAddress();
            return node;
        };
        back = prompt(ButtonPromptBlueprint::Back("BACK"));
        confirm = prompt(ButtonPromptBlueprint::Confirm("CONFIRM"));
        prompt(ButtonPromptBlueprint::Select("SELECT"));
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
                text.Tint = selected == position || token == '\r' ? Shaded : Secondary;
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
            text.Shadow = inMission;
        };
        set(heading, panel.Title, Shaded);
        set(status, panel.Status, ShadedFromARGB(0xFFB2CBB9));
        tree.EditLayout(section).Width = Length::Fraction(draft || panel.Roster || !panel.Details[0].Label.empty() ? .47f : .53f);
        tree.EditTransform(confirm).Opacity = panel.Rows[panel.Selected - panel.First].Enabled ? 1.f : .46f;
        set(hint, panel.Hint, panel.Alert ? ShadedFromARGB(0xFFFFA797) : Shaded);
        first = panel.First;
        visible = panel.Count;
        if (field)
        {
            tree.EditTransform(caret).Visible = false;
            tree.EditTransform(selection).Visible = false;
            field = {};
        }
        tree.EditTransform(meter).Visible = false;
        auto& slider = tree.EditLayout(meter);
        slider.Width = slider.Height = Length::Fixed(0.f);
        for (std::size_t i = 0; i < rows.size(); ++i)
        {
            const auto& row = panel.Rows[i];
            const auto& line = rows[i];
            const bool active = panel.Selected == i + first;
            const bool editing = active && draft;
            const bool shown = i < visible && (!draft || active);
            tree.EditTransform(line.Box).Visible = shown;
            tree.EditLayout(line.Box).Height = Length::Fixed(shown ? Pitch : 0.f);
            if (!shown)
                continue;
            auto& border = *tree.Edit<ButtonSelector>(line.Box);
            border.Frame = active ? ButtonSelector::OpenFrame : 0.f;
            if (active && line.Box != marked)
            {
                marked = line.Box;
                scan = 0.f;
            }
            auto& value = tree.EditLayout(line.Value);
            if (row.Volume >= 0 && !i)
            {
                tree.EditTransform(meter).Visible = true;
                slider.Height = Length::Fixed(10.f);
                slider.Width = Length::Fixed(105.f);
                *tree.Edit<LevelMeter>(meter) = { row.Volume, active ? Shaded : Secondary };
                value.Width = Length::Fixed(59.f);
            }
            else if (row.Value.empty() && !row.Field)
                value.Width = Length::Fixed(0.f);
            else
                value.Width = Length::Fraction(panel.CompactValues ? .36f : .55f);
            const auto idle = inMission ? ShadedFromARGB(0xFFB4CFBD) : Secondary;
            auto tint = active ? Shaded : idle;
            if (!row.Enabled)
                tint = Faded(Shaded, .45f);
            set(line.Label, row.Label, tint);
            set(line.Value, editing ? std::string(draft->Text()) : row.Value, tint);
            tree.Edit<Text>(line.Value)->Align.X = editing ? 0.f : 1.f;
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
        tree.EditLayout(keypad).Height = Length::Fixed(draft ? 161.f : 0.f);
        columns = 0;
        if (draft)
            ShowPad(EntryPad::For(draft->GetField()), key);
        for (std::size_t i = 0; i < info.size(); ++i)
        {
            const auto& line = info[i];
            const auto& row = panel.Details[i];
            const bool shown = !draft && !row.Label.empty() && (row.Enabled || !panel.Roster);
            tree.EditTransform(line.Box).Visible = shown;
            tree.EditLayout(line.Box).Height = Length::Fixed(shown ? Pitch : 0.f);
            if (!shown)
                continue;
            const float fraction = panel.Roster ? .6f : .4f;
            tree.EditLayout(line.Label).Width = Length::Fraction(row.Value.empty() ? 1.f : fraction);
            set(line.Label, row.Label, panel.Roster && panel.Local != i ? Shaded : Secondary);
            set(line.Value, row.Value, Shaded);
        }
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
        if (marked && scan < ButtonSelector::ScanFrames)
        {
            const float step = foundry::interface::MenuTiming::HasAnimations() ? delta * 30.f : ButtonSelector::ScanFrames;
            scan = std::min(ButtonSelector::ScanFrames, scan + step);
            tree.Edit<ButtonSelector>(marked)->Scan = scan;
        }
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
        Fit(status, Small);
        Fit(heading, CaptionSize);
        Fit(hint, Small);
        for (std::size_t i = 0; i < visible; ++i)
        {
            const auto& row = rows[i];
            Fit(row.Label, CaptionSize);
            Fit(row.Value, row.Value == field ? EntrySize : CaptionSize);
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
        if (HitTest(tree, back, point))
            return LobbyTarget::Back;
        if (HitTest(tree, confirm, point))
            return LobbyTarget::Confirm;
        return LobbyTarget::None;
    }

    int LobbyView::VolumeAt(Point point) const
    {
        Affine inverse;
        if (!tree.GetTransform(meter).Visible || !HitTest(tree, meter, point) || !tree.World(meter).Invert(inverse))
            return -1;
        const float x = inverse.Apply(point).X / std::max(1.f, tree.Slot(meter).Width);
        return static_cast<int>(x * (radio::PlayerVolume::Maximum / 10) + .5f) * 10;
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
