#pragma once

#include <foundry/ui/scene/Scene.hpp>
#include <multiplayer/session/Session.hpp>
#include <multiplayer/ui/ChatDraft.hpp>

namespace multiplayer::ui
{
    class ChatControl;

    /// Native modal keyboard and controller entry over an unpaused mission or room menu.
    class ChatScene final : public foundry::ui::scene::Scene
    {
    public:
        /// @param owner Tracks the editor until the scene exits.
        /// @param service Session to which this draft belongs.
        /// @param command Insert the leading slash.
        /// @param controller Show a controller keypad on entry.
        ChatScene(ChatControl& owner, session::Session& service, bool command, bool controller);

        /// @param painter BLACK's native canvas.
        /// @param log Current session history.
        /// @param menu Use the compact room-menu placement.
        static void Recent(foundry::ui::scene::Painter& painter, const session::ChatLog& log, bool menu = false);

    private:
        /// Release the owner's editor reference before the scene can be recycled.
        void Exit() override;
        /// @param time Current scene frame.
        /// @param input Exclusive text and button input.
        void Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input) override;
        /// @param painter Active game canvas.
        /// @param time Current frame for the caret.
        void Draw(foundry::ui::scene::Painter& painter, const foundry::ui::scene::FrameTime& time) override;
        /// Submit only local text. Keep the line after a rejected command.
        void Send();
        /// @param code Typed character or keypad control.
        void Type(char32_t code);

        static constexpr std::string_view Keys = "1234567890QWERTYUIOPASDFGHJKL/ZXCVBNM .<"; ///< Four rows, including space and erase.
        static constexpr int Columns = 10;                                                   ///< Keys per controller row.
        ChatControl& control;                                                                ///< Lives for the session, including pending pushes.
        session::Session& network;                                                           ///< Access on the same title thread as the lobby.
        session::Audience audience;                                                          ///< Pin seats while a command is being edited.
        ChatDraft draft;                                                                     ///< Local input, never shared until sent.
        std::string_view hint;                                                               ///< Entry validation error.
        std::size_t scroll = 0;                                                              ///< Number of newer lines skipped.
        int key = 0;                                                                         ///< Active controller key.
        bool menu;                                                                           ///< Return input when the game enters or leaves the mission.
        bool opening;                                                                        ///< Wait for the room's Select button to lift.
        bool keypad;                                                                         ///< Controller layout enabled.
        bool finishing = false;                                                              ///< Hold input until Return or Back is released.
    };
}
