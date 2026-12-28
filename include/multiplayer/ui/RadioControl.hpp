#pragma once

#include <foundry/input/controls/ModAction.hpp>
#include <multiplayer/radio/Radio.hpp>

namespace multiplayer::ui
{
    /// Mission-only push-to-talk. Focus changes and menu input end a transmission.
    class RadioControl
    {
    public:
        /// @param output Host stream, never opened by a dedicated server.
        explicit RadioControl(const foundry::host::platform::AudioOutput* output);

        /// @param network Current room.
        /// @param available Live gameplay, including spectating, without chat or menus.
        void Update(session::Session& network, bool available);

        /// @return Local and remote indicators for the HUD.
        const radio::Status& GetStatus() const noexcept
        {
            return device.GetStatus();
        }

    private:
        foundry::input::ModAction talk; ///< Rebindable keyboard and gamepad action.
        radio::Radio device;            ///< Local transceiver, independent of the pause mixer.
        bool armed = false;             ///< A new eligible window must observe a release before capturing.
    };
}
