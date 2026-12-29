#include <multiplayer/ui/ChatScene.hpp>

#include <multiplayer/ui/ChatControl.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/input/desktop/DesktopKeys.hpp>
#include <foundry/ui/scene/SceneInput.hpp>

namespace multiplayer::ui
{
    using namespace foundry::ui::scene;

    ChatScene::ChatScene(ChatControl& owner, session::Session& service, bool command, bool controller) :
        control(owner),
        network(service),
        audience(service.GetAudience()),
        menu(!black::Game::Get() || !black::Game::Get()->IsInMission()),
        opening(menu && controller),
        keypad(controller)
    {
        SetLayer(SceneLayer::Overlay);
        SetModal(true);
        SetWantsText(true);
        if (command)
            draft.Insert('/');
    }

    void ChatScene::Exit()
    {
        control.editor = nullptr;
    }

    void ChatScene::Send()
    {
        if (draft.GetText().find_first_not_of(' ') == std::string_view::npos)
        {
            finishing = true;
            return;
        }
        const auto result = network.Submit(draft.GetText(), audience);
        if (result == session::ChatResult::Rejected)
            draft.SelectAll();
        else
        {
            draft.Clear();
            audience = network.GetAudience();
        }
        scroll = 0;
        hint = {};
        finishing = result == session::ChatResult::Sent;
    }

    void ChatScene::Type(char32_t code)
    {
        hint = {};
        if (code == U'\n' || code == U'\r')
            Send();
        else if (code == U'\b')
            draft.Erase(false);
        else if (!draft.Insert(code))
            hint = protocol::Chat::Printable(code) ? "MESSAGE TOO LONG" : "UNSUPPORTED CHARACTER";
    }

    void ChatScene::Update(const FrameTime&, SceneInput& input)
    {
        using namespace foundry::input::keys;
        const auto room = network.GetRoom();
        const auto* game = black::Game::Get();
        if (!game || menu == game->IsInMission() || (!menu && game->Next))
            finishing = true;
        if (room.Local >= Capacity || !audience[room.Local] || network.GetParticipant(room.Local) != audience[room.Local])
            finishing = true;
        if (input.Pressed(MenuAction::Back))
            finishing = true;
        if (finishing)
        {
            if (!input.Held(MenuAction::Back) && !input.Held(MenuAction::Confirm) && !input.Held(MenuAction::Start))
                Close();
            input.ConsumeAll();
            return;
        }

        if (opening)
        {
            opening = input.Held(MenuAction::Confirm) || input.Held(MenuAction::Start);
            input.ConsumeAll();
            return;
        }

        constexpr unsigned Home = 0x4A;     ///< USB keyboard home.
        constexpr unsigned End = 0x4D;      ///< USB keyboard end.
        constexpr unsigned PageUp = 0x4B;   ///< Previous chat line.
        constexpr unsigned PageDown = 0x4E; ///< Next chat line.
        if (input.GetWheel() > 0 || input.IsKeyPressed(PageUp))
            scroll += network.GetChat().Get(scroll + 1) != nullptr;
        if (scroll && (input.GetWheel() < 0 || input.IsKeyPressed(PageDown)))
            --scroll;

        const bool ctrl = input.IsKeyHeld(LeftControl) || input.IsKeyHeld(RightControl);
        if (ctrl && input.IsKeyPressed(A))
            draft.SelectAll();
        else if (input.IsKeyPressed(Home) || input.IsKeyPressed(End))
            draft.Place(input.IsKeyPressed(End));
        else if (input.IsKeyPressed(Delete))
            draft.Erase(true);
        else if (!input.GetText().empty())
        {
            keypad = false;
            for (const auto code : input.GetText())
            {
                Type(code);
                if (code == U'\n' || code == U'\r')
                    break;
            }
        }
        else if (input.Pressed(MenuAction::Start) || input.IsKeyPressed(foundry::input::keys::Enter))
            Send();
        else if (input.IsKeyboard() && (input.Pressed(MenuAction::Left) || input.Pressed(MenuAction::Right)))
            draft.Move(input.Pressed(MenuAction::Right));
        else if (!input.IsKeyboard())
        {
            const int dx = input.Pressed(MenuAction::Right) - input.Pressed(MenuAction::Left);
            const int dy = input.Pressed(MenuAction::Down) - input.Pressed(MenuAction::Up);
            if (input.Pressed(MenuAction::Confirm) && keypad)
                Type(Keys[key] == '<' ? U'\b' : static_cast<char32_t>(Keys[key]));
            if (dx || dy || input.Pressed(MenuAction::Confirm))
            {
                keypad = true;
                constexpr int Rows = Keys.size() / Columns; ///< Controller grid height.
                const auto row = (key / Columns + dy + Rows) % Rows;
                const auto column = (key % Columns + dx + Columns) % Columns;
                key = row * Columns + column;
            }
        }
        input.ConsumeAll();
    }
}
