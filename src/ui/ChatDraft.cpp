#include <multiplayer/ui/ChatDraft.hpp>

#include <foundry/text/UTF8.hpp>

namespace multiplayer::ui
{
    bool ChatDraft::Insert(char32_t code)
    {
        if (!protocol::Chat::Printable(code))
            return false;
        if (selected)
            Clear();
        const auto length = code <= 127 ? 1u : 2u;
        if (count >= protocol::Chat::Length || text.size() + length > protocol::Chat::Limit)
            return false;
        if (length == 1)
            text.insert(cursor, 1, static_cast<char>(code));
        else
        {
            const char bytes[] = { static_cast<char>(0xC0 | (code >> 6)), static_cast<char>(0x80 | (code & 0x3F)) };
            text.insert(cursor, bytes, length);
        }
        cursor += length;
        ++count;
        return true;
    }

    void ChatDraft::Erase(bool forward)
    {
        if (selected)
            return Clear();
        const auto old = cursor;
        Move(forward);
        if (old == cursor)
            return;
        const auto first = std::min(old, cursor);
        text.erase(first, std::max(old, cursor) - first);
        cursor = first;
        --count;
    }

    void ChatDraft::Move(bool right) noexcept
    {
        if (selected)
            return Place(right);
        if (right && cursor < text.size())
            cursor += foundry::text::TrailingBytes(static_cast<unsigned char>(text[cursor])) + 1;
        else if (!right && cursor)
        {
            --cursor;
            while (cursor && (text[cursor] & 0xC0) == 0x80)
                --cursor;
        }
    }

    void ChatDraft::Place(bool end) noexcept
    {
        cursor = end ? text.size() : 0;
        selected = false;
    }

    void ChatDraft::SelectAll() noexcept
    {
        cursor = text.size();
        selected = !text.empty();
    }

    void ChatDraft::Clear() noexcept
    {
        text.clear();
        cursor = count = 0;
        selected = false;
    }
}
