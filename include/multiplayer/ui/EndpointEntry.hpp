#pragma once

#include <cstddef>
#include <string>

namespace multiplayer::ui
{
    /// A fixed-width controller field. Keyboard entry also accepts short octets and ports.
    class EndpointEntry
    {
    public:
        /// @param value Padded address or port owned by the lobby, borrowed until the edit ends.
        explicit EndpointEntry(std::string& value);
        /// @param value Lobby field being drawn.
        /// @return Whether the edit belongs to that field.
        bool IsEditing(const std::string& value) const noexcept;
        /// @return Draft with the controller cursor marked in brackets.
        std::string GetLabel() const;
        /// @param forward Select the next digit, or the previous one when false.
        void Move(bool forward);
        /// @param increase Raise the current digit, or lower it when false.
        void Step(bool increase);
        /// @param character A digit, decimal point or backspace from text input.
        void Type(char32_t character);
        /// Apply the draft to the original field. Cancelling simply drops the draft.
        void Apply();

    private:
        /// Finish a partially typed octet or port by padding it on the left.
        void Complete();

        std::string& target;    ///< Original field, independent of mouse hover.
        std::string draft;      ///< Dots stay fixed while editing.
        std::size_t cursor = 0; ///< Selected digit, never a dot.
    };
}
