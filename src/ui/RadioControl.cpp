#include <multiplayer/ui/RadioControl.hpp>

#include <multiplayer/session/Session.hpp>

#include <foundry/Features.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/input/Controls.hpp>

namespace multiplayer::ui
{
    using namespace foundry::input;

    RadioControl::RadioControl(const foundry::host::platform::AudioOutput* output) :
        talk(foundry::GetRuntime().GetFeatures().GetSettings(), "bmultiplayer", "radio", { "bmultiplayer/radio", DesktopKeys::Code("K"), -1 }, ButtonBit(PadInput::Click)),
        device(output)
    {
        talk.SetActive(false);
    }

    void RadioControl::Update(session::Session& network, bool available)
    {
        auto& runtime = foundry::GetRuntime();
        auto* controls = runtime.GetFeatures().GetControls();
        const auto room = network.GetRoom();
        const bool active = available && room.GetLocalPlayer() < Capacity && (room.Members & ~(1u << room.Local)) &&
                            !runtime.GetScenes().CapturesInput() && controls && controls->GetInput().IsFocused() &&
                            !controls->GetWindow().IsMenu() && !controls->GetWindow().IsInputReserved();
        talk.SetActive(active);
        const bool down = talk.IsHeld();
        armed = active && (armed || !down);
        device.Update(network, armed && down);
    }
}
