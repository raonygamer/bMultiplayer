#pragma once

#include <foundry/input/controls/ModAction.hpp>
#include <multiplayer/session/Session.hpp>

namespace multiplayer::ui
{
    class ChatScene;

    /// Keeps chat shortcuts out of the title's bindings while in a room.
    class ChatControl
    {
    public:
        static constexpr auto DefaultKey = "Y"; ///< T belongs to BLACK's suppressor toggle.

        /// @param service Session owning the history for the room.
        explicit ChatControl(session::Session& service);
        /// Release a live editor before unloading this mod.
        ~ChatControl();

        /// @param playing Whether the mission currently allows the editor.
        void Update(bool playing);
        /// @param command Start with the command prefix.
        /// @param controller Start with the on-screen keypad.
        /// @return Whether an editor opened for the current room.
        bool Open(bool command, bool controller);

        /// @return Whether the chat editor owns title input.
        bool Visible() const noexcept;

    private:
        friend class ChatScene;
        session::Session& network;       ///< Owner of the transcript and commands.
        foundry::input::ModAction speak; ///< Configured squad chat shortcut.
        foundry::input::ModAction slash; ///< Configured command shortcut.
        ChatScene* editor = nullptr;     ///< Owned by the native scene stack.
        bool held = false;               ///< Prevent opening again until the shortcut is released.
    };
}
