#pragma once

#include <multiplayer/Export.hpp>

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace multiplayer::ui
{
    /// Single-line lobby draft. Discarding a draft leaves the live connection settings unchanged.
    class MULTIPLAYER_API EndpointEntry
    {
    public:
        /// Input constraints and keyboard layout.
        enum class Field
        {
            Address, ///< IPv4 with an optional port suffix.
            Port,    ///< TCP and UDP port.
            Name     ///< Campaign callsign.
        };

        /// @param field Which setting is being edited.
        /// @param value Current contents, selected on focus.
        EndpointEntry(Field field, std::string_view value);

        /// @return Field receiving text.
        Field GetField() const noexcept
        {
            return field;
        }

        /// @return Complete draft.
        std::string_view Text() const noexcept
        {
            return draft;
        }

        /// @return Insertion point.
        std::size_t Cursor() const noexcept
        {
            return cursor;
        }

        /// @return Fixed end of the current selection.
        std::size_t Anchor() const noexcept
        {
            return anchor;
        }

        /// @param text New characters from a keyboard, paste or on-screen keypad.
        /// @return Whether the whole run fits, without accepting a truncated address.
        bool Insert(std::u32string_view text);
        /// @param forward Delete after the caret instead of backspace.
        void Erase(bool forward);
        /// Select all text for replacement.
        void SelectAll() noexcept;
        /// @param position Character boundary, clamped to the field.
        /// @param extend Retain the selection anchor.
        void Place(std::size_t position, bool extend = false) noexcept;
        /// @param right Direction of travel.
        /// @param extend Extend the selection.
        void Move(bool right, bool extend = false) noexcept;
        /// @param target Value to replace on success.
        /// @param port TCP and UDP port to update when supplied with an address.
        /// @return True only for a complete and usable value.
        bool Apply(std::string& target, std::string& port) const;

        /// @param text Decimal port.
        /// @return A nonzero TCP and UDP port or no value.
        static std::optional<std::uint16_t> Port(std::string_view text) noexcept;

    private:
        Field field;            ///< Expected syntax.
        std::string draft;      ///< Single-byte characters supported by the lobby font.
        std::size_t cursor;     ///< Active end of the selection.
        std::size_t anchor = 0; ///< Fixed end of the selection.
    };
}
