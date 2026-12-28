#pragma once

#include <foundry/input/controls/ModAction.hpp>
#include <foundry/ui/options/ModSettingsPage.hpp>
#include <multiplayer/radio/Radio.hpp>

#include <atomic>

namespace multiplayer::ui
{
    /// Mission voice activation and push-to-talk. Focus changes and menu input end a transmission.
    class RadioControl
    {
    public:
        /// @param context Owner of the local settings and the host audio services.
        explicit RadioControl(const foundry::ModContext& context);

        /// @param network Current room.
        /// @param available Live gameplay, including spectating, without chat or menus.
        /// @param listener Followed player or Unassigned for the local camera.
        void Update(session::Session& network, bool available, std::uint8_t listener = Unassigned);

        /// @return Local and remote indicators for the HUD.
        const radio::Status& GetStatus() const noexcept
        {
            return device.GetStatus();
        }

    private:
        /// Apply persisted levels and convert the activation threshold to a linear amplitude.
        void Configure();

        std::atomic<bool> dirty = true;                 ///< Changes propagate to the title thread before opening a device.
        radio::Preferences options;                     ///< Applied controls, copied into the radio worker.
        foundry::ui::options::ModSettingsPage settings; ///< Linked under the shared AUDIO page.
        foundry::input::ModAction talk;                 ///< Rebindable keyboard and gamepad action.
        radio::Radio device;                            ///< Local transceiver, including the listener's room send.
        bool armed = false;                             ///< A new eligible window must observe a release before capturing.
    };
}
