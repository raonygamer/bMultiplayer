#include <multiplayer/ui/EndpointEntry.hpp>

#include <multiplayer/platform/Endpoint.hpp>

#include <algorithm>
#include <charconv>

namespace multiplayer::ui
{
    EndpointEntry::EndpointEntry(Field kind, std::string_view value) :
        field(kind),
        draft(value),
        cursor(value.size())
    {
    }

    void EndpointEntry::SelectAll() noexcept
    {
        anchor = 0;
        cursor = draft.size();
    }

    void EndpointEntry::Place(std::size_t position, bool extend) noexcept
    {
        cursor = std::min(position, draft.size());
        if (!extend)
            anchor = cursor;
    }

    void EndpointEntry::Move(bool right, bool extend) noexcept
    {
        if (!extend && cursor != anchor)
            Place(right ? std::max(cursor, anchor) : std::min(cursor, anchor));
        else if (right)
            Place(cursor + 1, extend);
        else if (cursor)
            Place(cursor - 1, extend);
    }

    void EndpointEntry::Erase(bool forward)
    {
        if (anchor == cursor)
        {
            if (forward && cursor < draft.size())
                ++anchor;
            else if (!forward && cursor)
                --anchor;
        }
        const auto first = std::min(cursor, anchor);
        draft.erase(first, std::max(cursor, anchor) - first);
        Place(first);
    }

    bool EndpointEntry::Insert(std::u32string_view text)
    {
        if (text.empty())
            return true;
        const auto first = std::min(cursor, anchor);
        const auto replaced = std::max(cursor, anchor) - first;
        const auto numeric = field == Field::Address ? 21u : 5u;
        const auto limit = field == Field::Name ? 18u : numeric;
        if (draft.size() - replaced + text.size() > limit)
            return false;
        std::string value;
        value.reserve(text.size());
        for (const auto c : text)
        {
            if (field == Field::Name)
            {
                if (c < U' ' || c > U'~' || c == U'[' || c == U']')
                    return false;
                value += static_cast<char>(c >= U'a' && c <= U'z' ? c - U'a' + U'A' : c);
            }
            else if ((c >= U'0' && c <= U'9') || (field == Field::Address && (c == U'.' || c == U':')))
                value += static_cast<char>(c);
            else
                return false;
        }
        draft.replace(first, replaced, value);
        Place(first + value.size());
        return true;
    }

    std::optional<std::uint16_t> EndpointEntry::Port(std::string_view text) noexcept
    {
        if (text.empty() || text.size() > 5)
            return std::nullopt;
        std::uint16_t port = 0;
        const auto* end = text.data() + text.size();
        const auto [next, error] = std::from_chars(text.data(), end, port);
        if (!port || next != end || error != std::errc())
            return std::nullopt;
        return port;
    }

    bool EndpointEntry::Apply(std::string& target, std::string& port) const
    {
        const auto text = Text();
        if (field == Field::Name)
        {
            const auto first = text.find_first_not_of(' ');
            if (first == text.npos || text.size() > 18)
                return false;
            target = text.substr(first, text.find_last_not_of(' ') - first + 1);
            return true;
        }
        if (field == Field::Port)
        {
            const auto number = Port(text);
            if (!number)
                return false;
            target = std::to_string(*number);
            return true;
        }
        const auto split = text.find(':');
        platform::Endpoint host;
        if (!host.Parse(text.substr(0, split)) || !host.IsUnicast())
            return false;
        if (split != text.npos)
        {
            const auto number = Port(text.substr(split + 1));
            if (!number)
                return false;
            port = std::to_string(*number);
        }
        target = host.Text();
        return true;
    }
}
