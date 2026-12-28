#include <multiplayer/ui/RadioControl.hpp>

#include <multiplayer/session/Session.hpp>

#include <foundry/Features.hpp>
#include <foundry/Mod.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/input/Controls.hpp>
#include <foundry/ui/options/OptionCatalog.hpp>
#include <foundry/ui/options/SharedPages.hpp>

#include <cmath>

namespace multiplayer::ui
{
    using namespace foundry::input;

    namespace
    {
        /// Row indices of the local AUDIO page.
        enum Row : std::size_t
        {
            Input,     ///< Microphone authorization.
            Gain,      ///< Level before activity detection.
            Threshold, ///< RMS gate.
            Volume,    ///< Other people's volume.
            Range,     ///< Maximum proximity distance.
            RoomSend,  ///< Reverb send.
            Filter,    ///< Long-distance radio effect.
            Count      ///< Number of rows.
        };
    }

    using namespace foundry::ui::options;

    RadioControl::RadioControl(const foundry::ModContext& context) :
        settings(context, { ModSetting::Choice("voice_mode", "bmultiplayer/voice_mode", { "bmultiplayer/radio", "bmultiplayer/voice_activity", "bmultiplayer/listen_only" }), ModSetting::Range("mic_gain", "bmultiplayer/mic_gain", 100, 25, 200, 5, "%"), ModSetting::Range("voice_threshold", "bmultiplayer/voice_threshold", -40, -60, -16, 2, " DBFS"), ModSetting::Range("voice_volume", "bmultiplayer/voice_volume", 100, 0, 150, 5, "%"), ModSetting::Range("voice_distance", "bmultiplayer/voice_distance", 50, 0, 100, 5, " M"), ModSetting::Range("voice_reverb", "bmultiplayer/voice_reverb", 65, 0, 100, 5, "%"), ModSetting::Toggle("radio_filter", "bmultiplayer/radio_filter", true) }, [this](std::size_t)
    {
        dirty = true;
    }, { .Describe = [this](std::size_t index)
    {
        return std::string(index == Range && !settings.Value(Range) ? "bmultiplayer/radio_only" : "");
    },
         .Available = [this](std::size_t index)
    {
        const auto mode = static_cast<radio::Mode>(settings.Value(Input));
        if (index == Threshold)
            return mode == radio::Mode::VoiceActivity;
        return index != Gain || mode != radio::Mode::ListenOnly;
    },
         .Activate = {},
         .Progress = {} }),
        talk(foundry::GetRuntime().GetFeatures().GetSettings(), "bmultiplayer", "radio", { "bmultiplayer/radio", DesktopKeys::Code("K"), -1 }, ButtonBit(PadInput::Click)),
        device(context.Host.AudioOutput, context.Host.Mixer)
    {
        talk.SetActive(false);
        const auto& page = pages::Sound;
        foundry::GetRuntime().GetOptions().Page(page.ID, std::string(page.Title), page.Order)->Add(settings.MakeLink("bmultiplayer/squad_radio", Input, Count), 650);
    }

    void RadioControl::Configure()
    {
        options.Input = static_cast<radio::Mode>(settings.Value(Input));
        options.Threshold = std::pow(10.f, settings.Value(Threshold) * .05f);
        options.Gain = settings.Value(Gain) * .01f;
        options.Volume = settings.Value(Volume) * .01f;
        options.Distance = static_cast<float>(settings.Value(Range));
        options.Reverb = settings.Value(RoomSend) * .01f;
        options.Colour = settings.IsEnabled(Filter);
    }

    void RadioControl::Update(session::Session& network, bool available, const ViewFrame* listener)
    {
        if (dirty.load(std::memory_order_acquire) && dirty.exchange(false))
            Configure();
        auto& runtime = foundry::GetRuntime();
        auto* controls = runtime.GetFeatures().GetControls();
        const auto room = network.GetRoom();
        const bool active = available && room.GetLocalPlayer() < Capacity && (room.Members & ~(1u << room.Local)) &&
                            !runtime.GetScenes().CapturesInput() && controls && controls->GetInput().IsFocused() &&
                            !controls->GetWindow().IsMenu() && !controls->GetWindow().IsInputReserved();
        talk.SetActive(active && options.Input == radio::Mode::PushToTalk);
        const bool down = talk.IsHeld();
        armed = active && (armed || !down);
        const bool capture = options.Input == radio::Mode::VoiceActivity ? active : armed && down;
        device.Update(network, capture, options, listener);
    }
}
