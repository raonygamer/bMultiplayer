#pragma once

#include <multiplayer/protocol/Chat.hpp>

#include <string>

namespace multiplayer::ui
{
    /// Single-line native chat editor. Byte offsets always lie between complete UTF-8 characters.
    class MULTIPLAYER_API ChatDraft
    {
    public:
        /// @return Entire typed line.
        std::string_view GetText() const noexcept
        {
            return text;
        }

        /// @return Insertion byte offset.
        std::size_t GetCursor() const noexcept
        {
            return cursor;
        }

        /// @return Whether the next input replaces the line.
        bool Selected() const noexcept
        {
            return selected;
        }

        /// @param code One typed character or keypad letter.
        /// @return Whether the glyph is supported and fits the wire limit.
        bool Insert(char32_t code);
        /// @param forward Delete at the caret instead of backspace.
        void Erase(bool forward);
        /// @param right Move toward the end of the line.
        void Move(bool right) noexcept;
        /// @param end Choose the end instead of the start of the draft.
        void Place(bool end) noexcept;
        /// Select the entire draft for replacement.
        void SelectAll() noexcept;
        /// Clear the draft and its selection.
        void Clear() noexcept;

    private:
        std::string text;       ///< UTF-8 accepted by the wire codec, including temporary edge spaces.
        std::size_t cursor = 0; ///< Byte offset at a character boundary.
        std::size_t count = 0;  ///< Printed character count.
        bool selected = false;  ///< Ctrl+A selection.
    };
}
