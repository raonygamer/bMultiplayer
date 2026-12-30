#pragma once

#include <foundry/host/platform/AudioInput.hpp>
#include <foundry/input/controls/ModAction.hpp>
#include <foundry/ui/options/ModSettingsPage.hpp>
#include <multiplayer/radio/Radio.hpp>

#include <atomic>

namespace multiplayer::ui
{
    /// Room voice activation and push-to-talk, independent of mission and HUD state.
    class RadioControl
    {
    public:
        /// @param context Owner of the local settings and the host audio services.
        explicit RadioControl(const foundry::ModContext& context);

        /// @param network Current room.
        /// @param playing Whether gameplay owns the controls this frame.
        /// @param listener Optional spectator view, borrowed for this update.
        void Update(session::Session& network, bool playing, const ViewFrame* listener = nullptr);

        /// @return Local and remote indicators for the HUD.
        const radio::Status& GetStatus() const noexcept
        {
            return device.GetStatus();
        }

        /// @param slot Another participant's seat.
        /// @return Local gain for voice and shared media, zero while muted. Read on the title thread.
        float GetVolume(std::uint8_t slot) const noexcept
        {
            return slot < Capacity ? options.Levels[slot] : 0.f;
        }

        /// @param slot Current roster entry.
        /// @return Level shown while muted as well as when audible.
        int GetPercent(std::uint8_t slot) const noexcept
        {
            return slot < Capacity ? players[slot].Percent : 0;
        }

        /// @param slot Current roster entry.
        /// @param participant Expected occupant of the seat.
        /// @param percent Desired local level for this person.
        void SetPercent(std::uint8_t slot, std::uint32_t participant, int percent) noexcept;

        /// @return Existing AUDIO controls shared with the local player's squad panel.
        foundry::ui::options::OptionPage& GetPage() noexcept
        {
            return *page;
        }

    private:
        /// Apply persisted levels and convert the activation threshold to a linear amplitude.
        void Configure();
        /// Refresh recording endpoints without opening any of them.
        void RefreshInputs();
        /// @param direction Menu direction.
        /// @return Whether another recording endpoint could be selected.
        bool SwitchInput(int direction);
        /// @return Current physical device caption or a localized system status.
        std::string InputName() const;

        std::atomic<bool> dirty = true;                                  ///< Changes propagate to the title thread before opening a device.
        radio::Preferences options;                                      ///< Applied controls, copied into the radio worker.
        std::array<radio::PlayerVolume, Capacity> players = {};          ///< Levels bound to connection identities.
        const foundry::host::platform::AudioOutput* output;              ///< Host whose recording endpoints we enumerate.
        std::vector<foundry::host::platform::AudioInput::Device> inputs; ///< Stable choices during this visit.
        std::string microphone;                                          ///< Saved device name. Empty follows the operating system.
        foundry::ui::options::ModSettingsPage settings;                  ///< Linked under the shared AUDIO page.
        foundry::ui::options::OptionPage* page;                          ///< Owned by the catalog link for the settings lifetime.
        foundry::input::ModAction talk;                                  ///< Rebindable keyboard and gamepad action.
        radio::Radio device;                                             ///< Local transceiver, including the listener's room send.
        bool armed = false;                                              ///< A new eligible window must observe a release before capturing.
    };
}
