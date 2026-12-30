#include <multiplayer/ui/ChatControl.hpp>

#include <multiplayer/ui/ChatScene.hpp>

#include <foundry/Features.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/input/Controls.hpp>

#include <utility>

namespace multiplayer::ui
{
    using foundry::input::ButtonBit;
    using foundry::input::DesktopKeys;
    using foundry::input::PadInput;

    ChatControl::ChatControl(session::Session& service) :
        network(service),
        speak(foundry::GetRuntime().GetFeatures().GetSettings(), "bmultiplayer", "chat", { "bmultiplayer/chat", DesktopKeys::Code(DefaultKey), -1 }, ButtonBit(PadInput::DoubleTap)),
        slash(foundry::GetRuntime().GetFeatures().GetSettings(), "bmultiplayer", "command", { "bmultiplayer/command", DesktopKeys::Code("Slash"), -1 })
    {
        speak.SetActive(false);
        slash.SetActive(false);
    }

    ChatControl::~ChatControl()
    {
        if (Visible())
            foundry::GetRuntime().GetScenes().Remove(*editor);
    }

    bool ChatControl::Visible() const noexcept
    {
        return editor != nullptr;
    }

    bool ChatControl::Open(bool command, bool controller)
    {
        const auto room = network.GetRoom();
        if (room.Local >= Capacity || !(room.Members & (1u << room.Local)) || Visible())
            return false;
        editor = &foundry::GetRuntime().GetScenes().Push<ChatScene>(*this, network, command, controller);
        return true;
    }

    void ChatControl::Update(bool playing)
    {
        auto& runtime = foundry::GetRuntime();
        auto* controls = runtime.GetFeatures().GetControls();
        const bool active = playing && !editor && !runtime.GetScenes().CapturesInput() && controls &&
                            controls->GetInput().IsFocused() && !controls->GetWindow().IsMenu() && !controls->GetWindow().IsInputReserved();
        speak.SetActive(active);
        slash.SetActive(active);
        const bool down = speak.IsHeld() || slash.IsHeld();
        if (!std::exchange(held, down) && down)
            Open(slash.IsHeld(), speak.GetSources().Controller || slash.GetSources().Controller);
    }
}
