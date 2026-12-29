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
            Input,      ///< Microphone authorization.
            Gain,       ///< Level before activity detection.
            Threshold,  ///< RMS gate.
            Volume,     ///< Other people's volume.
            Range,      ///< Maximum proximity distance.
            RoomSend,   ///< Reverb send.
            Filter,     ///< Long-distance radio effect.
            Background, ///< Keep automatic capture when another app has focus.
            Count       ///< Number of rows.
        };
    }

    using namespace foundry::ui::options;

    RadioControl::RadioControl(const foundry::ModContext& context) :
        settings(context, {
                              ModSetting::Choice("voice_mode", "bmultiplayer/voice_mode", { "bmultiplayer/radio", "bmultiplayer/voice_activity", "bmultiplayer/listen_only" }),
                              ModSetting::Range("mic_gain", "bmultiplayer/mic_gain", 100, 25, 200, 5, "%"),
                              ModSetting::Range("voice_threshold", "bmultiplayer/voice_threshold", -40, -60, -16, 2, " DBFS"),
                              ModSetting::Range("voice_volume", "bmultiplayer/voice_volume", 100, 0, 150, 5, "%"),
                              ModSetting::Range("voice_distance", "bmultiplayer/voice_distance", 50, 0, 100, 5, " M"),
                              ModSetting::Range("voice_reverb", "bmultiplayer/voice_reverb", 65, 0, 100, 5, "%"),
                              ModSetting::Toggle("radio_filter", "bmultiplayer/radio_filter", true),
                              ModSetting::Toggle("background_mic", "bmultiplayer/background_mic", true),
                          },
                 [this](std::size_t)
    {
        dirty = true;
    }, { .Describe = [this](std::size_t index)
    {
        return std::string(index == Range && !settings.Value(Range) ? "bmultiplayer/radio_only" : "");
    },
         .Available = [this](std::size_t index)
    {
        const auto mode = static_cast<radio::Mode>(settings.Value(Input));
        if (index == Threshold || index == Background)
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

    void RadioControl::Update(session::Session& network, bool playing, const ViewFrame* listener)
    {
        if (dirty.load(std::memory_order_acquire) && dirty.exchange(false))
            Configure();
        auto& runtime = foundry::GetRuntime();
        auto* controls = runtime.GetFeatures().GetControls();
        const auto room = network.GetRoom();
        const bool background = options.Input == radio::Mode::VoiceActivity && settings.IsEnabled(Background);
        const bool active = room.GetLocalPlayer() < Capacity && (room.Members & room.Playable() & ~(1u << room.Local)) &&
                            controls && (background || controls->GetInput().IsFocused()) && !controls->GetWindow().IsInputReserved();
        const bool manual = active && options.Input == radio::Mode::PushToTalk;
        const bool gameplay = manual && playing && !controls->GetWindow().IsMenu() && !controls->GetWindow().IsTextEntry();
        talk.SetActive(gameplay);
        bool down = false;
        if (manual)
        {
            if (gameplay && armed)
                down = talk.IsHeld();
            else
            {
                // Menu navigation still receives its buttons. Never treat a character
                // typed into the chat or address field as a microphone request.
                const auto sample = talk.Sample(&controls->GetKeys(), controls->GetPorts().GetPressedButtons());
                down = sample.Controller || sample.Desktop;
                if (sample.Desktop && controls->GetWindow().IsTextEntry() && !sample.Controller)
                    armed = false;
            }
        }
        armed = manual && (armed || !down);
        const bool capture = options.Input == radio::Mode::VoiceActivity ? active : armed && down;
        device.Update(network, capture, options, listener);
    }
}
