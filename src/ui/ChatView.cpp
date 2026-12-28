#include <multiplayer/ui/ChatScene.hpp>

#include <foundry/ui/scene/Painter.hpp>
#include <foundry/ui/screens/MovieStage.hpp>

#include <algorithm>
#include <chrono>

namespace multiplayer::ui
{
    using namespace foundry::ui::scene;

    namespace
    {
        using foundry::ui::screens::ShadedFromARGB;
        using session::ChatLine;

        constexpr auto Brass = ShadedFromARGB(0xFFEAC77F); ///< Squad sender and active caret.
        constexpr auto Ivory = ShadedFromARGB(0xFFF3F1E6); ///< Radio text.
        constexpr auto Paper = ShadedFromARGB(0xFFB6C6C3); ///< Local output and controller hints.
        constexpr auto Blue = ShadedFromARGB(0xFF95D8F0);  ///< Whispers.
        constexpr auto Ink = ShadedFromARGB(0xED090B0B);   ///< Text entry background.
        constexpr auto Shade = ShadedFromARGB(0xB5090A09); ///< Transparent feed backing.
        constexpr float Font = 13.f;                       ///< Message size on the 480-line canvas.
        constexpr float Line = 17.f;                       ///< Pitch of the transcript.

        // The crouch icon fades after the player stands. Reserve its column
        // throughout play so the chat position stays fixed as the stance changes.
        constexpr float StanceWidth = 61.f; ///< Reserved HUD width beyond the safe margin.

        /// @param painter Native font metrics.
        /// @param text Remaining UTF-8 message.
        /// @param width Available width after any sender label.
        /// @return Length in bytes of a complete row, preferring word boundaries.
        std::size_t Fit(Painter& painter, std::string_view text, float width)
        {
            if (painter.Measure(text, Font) <= width)
                return text.size();
            std::size_t first = 0, end = text.size();
            while (first + 1 < end)
            {
                auto point = (first + end) / 2;
                if ((text[point] & 0xC0) == 0x80)
                    --point;
                if (point == first)
                    break;
                if (painter.Measure(text.substr(0, point), Font) <= width)
                    first = point;
                else
                    end = point;
            }
            const auto space = text.rfind(' ', first);
            if (space != std::string_view::npos && space > first / 2)
                return space;
            return first;
        }

        /// @param painter Active game canvas.
        /// @param log Session-owned lines in newest-first order.
        /// @param x Left edge of the history.
        /// @param bottom Bottom edge above the keyboard or gameplay safe margin.
        /// @param width Full line width.
        /// @param rows Maximum physical lines to show.
        /// @param scroll Number of newer messages skipped by the editor.
        /// @param open Show older messages without fading while typing.
        void Transcript(Painter& painter, const session::ChatLog& log, float x, float bottom, float width, unsigned rows, std::size_t scroll, bool open)
        {
            using namespace std::chrono;
            const auto now = static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
            const auto available = rows;
            while (rows)
            {
                const auto* line = log.Get(scroll++);
                if (!line)
                    break;
                const auto age = now - std::min(line->Time, now);
                if (!open && age >= 8000)
                    break;
                const float opacity = open || age <= 7000 ? 1.f : (8000 - age) * .001f;
                const auto style = line->Kind;
                const auto accent = style == ChatLine::Style::Squad ? Brass : style == ChatLine::Style::Notice ? Paper
                                                                                                               : Blue;
                const float label = line->Name.empty() ? 0.f : std::min(width * .55f, painter.Measure(line->Name, Font) + 8);
                std::array<std::string_view, 12> parts;
                std::size_t count = 0;
                std::string_view remaining(line->Text);
                while (!remaining.empty() && count < parts.size())
                {
                    const auto length = Fit(painter, remaining, width - 18 - (count ? 0.f : label));
                    if (!length)
                        break;
                    parts[count++] = remaining.substr(0, length);
                    remaining.remove_prefix(length);
                    while (!remaining.empty() && remaining.front() == ' ')
                        remaining.remove_prefix(1);
                }
                if (!count || (count > rows && rows != available))
                    break;
                const bool preview = count > rows;
                if (preview)
                {
                    count = rows;
                    auto& last = parts[count - 1];
                    last = last.substr(0, Fit(painter, last, width - 18 - (count == 1 ? label : 0.f) - painter.Measure("...", Font)));
                }
                rows -= static_cast<unsigned>(count);
                const float height = count * Line + 3;
                bottom -= height;
                painter.Rectangle({ x, bottom, width, height }, Faded(open ? Ink : Shade, opacity));
                painter.Rectangle({ x, bottom + 1, 1.6f, height - 2 }, Faded(accent, opacity));
                const float left = x + 8;
                if (label)
                {
                    painter.PushClip({ left, bottom, label - 4, height });
                    painter.Text(line->Name, { left, bottom + 3 }, Font, Faded(accent, opacity), TextAlign::Left, true);
                    painter.PopClip();
                }
                const auto tint = Faded(style == ChatLine::Style::Notice ? Paper : Ivory, opacity);
                for (std::size_t i = 0; i < count; ++i)
                {
                    const auto column = left + (i ? 0.f : label);
                    const auto row = bottom + 3 + i * Line;
                    painter.Text(parts[i], { column, row }, Font, tint, TextAlign::Left, true);
                    if (preview && i + 1 == count)
                        painter.Text("...", { column + painter.Measure(parts[i], Font), row }, Font, tint, TextAlign::Left, true);
                }
            }
        }
    }

    void ChatScene::Recent(Painter& painter, const session::ChatLog& log, bool menu)
    {
        if (!log.Get(0))
            return;
        const float width = painter.GetWidth();
        if (menu)
        {
            // Reserve the final line of the command column, above the hint and prompts.
            const float content = std::min(width, 962.f);
            Transcript(painter, log, (width - content) * .5f + 32.f, painter.GetHeight() - 86.f, content * .5f - 40.f, 1, 0, false);
        }
        else
            Transcript(painter, log, width * .05f + StanceWidth, painter.GetHeight() - 26.f, std::min(364.f, width * .54f), 4, 0, false);
    }

    void ChatScene::Draw(Painter& painter, const FrameTime& time)
    {
        if (finishing)
            return;
        if (menu)
            painter.Rectangle({ 0, 0, painter.GetWidth(), painter.GetHeight() }, ShadedFromARGB(0xDA040907));
        const float x = painter.GetWidth() * .05f + (menu ? 0.f : StanceWidth);
        const float width = std::min(412.f, painter.GetWidth() * .64f);
        const float top = painter.GetHeight() - (keypad ? 166.f : 68.f) - (menu ? 54.f : 0.f);
        Transcript(painter, network.GetChat(), x, top - 3, width, 10, scroll, true);

        const auto text = draft.GetText();
        const auto label = text.starts_with('/') && !text.starts_with("//") ? "CMD" : "SQUAD";
        const float start = x + 8 + painter.Measure(label, Font) + 10;
        const float available = x + width - 8 - start;
        const float caret = painter.Measure(text.substr(0, draft.GetCursor()), Font);
        const float shift = std::max(0.f, caret - available + 3);
        painter.Rectangle({ x, top, width, 25 }, Ink);
        painter.Rectangle({ x, top, 2, 25 }, Brass);
        painter.Text(label, { x + 8, top + 6 }, Font, Brass, TextAlign::Left, true);
        painter.PushClip({ start, top, available, 25 });
        if (draft.Selected())
            painter.Rectangle({ start, top + 4, std::min(available, caret), 17 }, Faded(Brass, .44f));
        painter.Text(text, { start - shift, top + 6 }, Font, Ivory, TextAlign::Left, true);
        if (static_cast<int>(time.Time * 2) % 2 == 0)
            painter.Rectangle({ start + caret - shift, top + 5, 1.2f, 15 }, Brass);
        painter.PopClip();

        if (keypad)
        {
            const float cell = width / Columns;
            for (std::size_t i = 0; i < Keys.size(); ++i)
            {
                const bool active = i == static_cast<std::size_t>(key);
                const float left = x + (i % Columns) * cell;
                const float y = top + 27 + (i / Columns) * 24;
                painter.Rectangle({ left, y, cell - 1, 23 }, active ? Brass : Ink);
                const auto face = Keys[i] == '<' ? "DEL" : Keys[i] == ' ' ? "SPC"
                                                                          : Keys.substr(i, 1);
                painter.Text(face, { left + cell * .5f, y + 5 }, Font, active ? Ink : Ivory, TextAlign::Centre);
            }
        }
        const auto controls = keypad ? "A  TYPE      START  SEND      B  CANCEL" : "ENTER  SEND      ESC  CANCEL      /HELP";
        painter.Text(hint.empty() ? controls : hint, { x + 5, top + (keypad ? 126.f : 29.f) }, 11, hint.empty() ? Paper : Brass, TextAlign::Left, true);
    }
}
