#include <multiplayer/ui/EndpointEntry.hpp>

#include <algorithm>

namespace multiplayer::ui
{
    EndpointEntry::EndpointEntry(std::string& value) :
        target(value),
        draft(value)
    {
    }

    bool EndpointEntry::IsEditing(const std::string& value) const noexcept
    {
        return &target == &value;
    }

    std::string EndpointEntry::GetLabel() const
    {
        auto label = draft;
        label.insert(cursor + 1, "]");
        label.insert(cursor, "[");
        return label;
    }

    void EndpointEntry::Complete()
    {
        // Only the number under the cursor can contain unfinished digits.
        auto first = draft.rfind('.', cursor) + 1;
        auto end = std::min(draft.size(), draft.find('.', cursor));
        auto next = std::remove(draft.begin() + first, draft.begin() + end, '-');
        if (next != draft.begin() + end)
        {
            std::move_backward(draft.begin() + first, next, draft.begin() + end);
            std::fill_n(draft.begin() + first, draft.begin() + end - next, '0');
        }
    }

    void EndpointEntry::Move(bool forward)
    {
        Complete();
        do
        {
            cursor = (cursor + (forward ? 1 : draft.size() - 1)) % draft.size();
        }
        while (draft[cursor] == '.');
    }

    void EndpointEntry::Step(bool increase)
    {
        Complete();
        char& digit = draft[cursor];
        digit = '0' + (digit - '0' + (increase ? 1 : 9)) % 10;
    }

    void EndpointEntry::Type(char32_t character)
    {
        if (character == U'\b')
        {
            if (!cursor || draft[cursor - 1] == '.')
                Complete();
            do
            {
                cursor = (cursor + draft.size() - 1) % draft.size();
            }
            while (draft[cursor] == '.');
            draft[cursor] = '-';
            return;
        }
        if (character == U'.')
        {
            // A full octet already advanced to the next one.
            if (cursor && draft[cursor - 1] != '.')
            {
                const auto dot = draft.find('.', cursor);
                if (dot != draft.npos)
                {
                    Complete();
                    cursor = dot + 1;
                }
            }
            return;
        }
        if (character < U'0' || character > U'9')
            return;
        if (!cursor || draft[cursor - 1] == '.')
            std::fill(draft.begin() + cursor, draft.begin() + std::min(draft.size(), draft.find('.', cursor)), '-');
        draft[cursor] = static_cast<char>(character);
        cursor = (cursor + 1) % draft.size();
        if (draft[cursor] == '.')
            ++cursor;
    }

    void EndpointEntry::Apply()
    {
        Complete();
        target = draft;
    }
}
