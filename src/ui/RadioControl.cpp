#include <multiplayer/ui/RadioControl.hpp>

#include <multiplayer/session/Session.hpp>

#include <foundry/Features.hpp>
#include <foundry/Mod.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/input/Controls.hpp>
#include <foundry/ui/options/OptionCatalog.hpp>
#include <foundry/ui/options/SharedPages.hpp>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>

namespace multiplayer::ui
{
    using namespace foundry::input;

    namespace
    {
        using Device = foundry::host::platform::AudioInput::Device;         ///< Audio endpoint in the host session.
        constexpr auto Missing = std::numeric_limits<std::uint32_t>::max(); ///< Never redirect a missing microphone to the default.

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
        output(context.Host.AudioOutput),
        microphone(foundry::GetRuntime().GetFeatures().GetSettings().Text("bmultiplayer", "voice_device", "")),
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
        if (!microphone.empty())
            RefreshInputs();
        auto link = settings.MakeLink("bmultiplayer/squad_radio", Input, Count);
        page = link.GetLinked();
        page->Opened = [this]
        {
            RefreshInputs();
        };
        page->Closed = []
        {
            foundry::GetRuntime().GetFeatures().GetSettings().Save();
        };
        auto selector = OptionRow::Custom("bmultiplayer/voice_device", [this]
        {
            return InputName();
        }, [this](int direction)
        {
            return SwitchInput(direction);
        }, [this]
        {
            return SwitchInput(1);
        });
        selector.SetAvailable([this]
        {
            return !inputs.empty() || !microphone.empty();
        });
        page->Add(std::move(selector), Input);
        const auto& sound = pages::Sound;
        foundry::GetRuntime().GetOptions().Page(sound.ID, std::string(sound.Title), sound.Order)->Add(std::move(link), 650);
    }

    void RadioControl::RefreshInputs()
    {
        inputs.clear();
        if (output)
            inputs = foundry::host::platform::AudioInput::GetDevices(*output);
        if (microphone.empty())
            return;
        const auto found = std::ranges::find(inputs, options.Device, &Device::ID);
        if (found != inputs.end() && found->Name == microphone)
            return;
        // Platform IDs expire on removal or restart. Only restore by name when unambiguous.
        options.Device = Missing;
        if (std::ranges::count(inputs, microphone, &Device::Name) == 1)
            options.Device = std::ranges::find(inputs, microphone, &Device::Name)->ID;
    }

    bool RadioControl::SwitchInput(int direction)
    {
        const auto found = std::ranges::find(inputs, options.Device, &Device::ID);
        const auto count = inputs.size() + 1;
        const auto current = found == inputs.end() ? 0 : static_cast<std::size_t>(found - inputs.begin()) + 1;
        const auto offset = direction > 0 ? 1 : count - 1;
        const auto next = options.Device == Missing ? 0 : (current + offset) % count;
        if (next == current && options.Device != Missing)
            return false;
        options.Device = next ? inputs[next - 1].ID : 0;
        microphone = next ? inputs[next - 1].Name : "";
        foundry::GetRuntime().GetFeatures().GetSettings().SetText("bmultiplayer", "voice_device", microphone);
        return true;
    }

    std::string RadioControl::InputName() const
    {
        if (microphone.empty())
            return "bmultiplayer/system_default";
        if (options.Device == Missing)
            return "bmultiplayer/unavailable";
        auto label = microphone;
        for (auto& letter : label)
            if (letter >= 'a' && letter <= 'z')
                letter -= 'a' - 'A';
        if (std::ranges::count(inputs, microphone, &Device::Name) > 1)
            label += std::format(" [{}]", options.Device);
        return label;
    }

    void RadioControl::SetPercent(std::uint8_t slot, std::uint32_t participant, int percent) noexcept
    {
        if (slot < Capacity && participant && players[slot].Participant == participant)
            players[slot].Percent = std::clamp(percent, 0, radio::PlayerVolume::Maximum);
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
        const auto audience = network.GetAudience();
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            options.Levels[slot] = players[slot].Apply(audience[slot], network.IsMuted(slot));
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
