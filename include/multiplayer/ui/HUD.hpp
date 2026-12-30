#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/campaign/Pause.hpp>
#include <multiplayer/radio/Radio.hpp>
#include <multiplayer/session/Session.hpp>
#include <multiplayer/ui/Callsigns.hpp>
#include <multiplayer/ui/ItemArt.hpp>
#include <multiplayer/ui/SpectatorPanel.hpp>

#include <foundry/ui/scene/Scene.hpp>

namespace multiplayer::ui
{
    /// Native, non-interactive teammate and rescue indicators.
    class MULTIPLAYER_API HUD final : public foundry::ui::scene::Scene
    {
    public:
        /// @param service Current mission samples.
        /// @param recovery Local downed player and camera state.
        /// @param characters Remote simulation availability.
        /// @param pause State of the host's mission clock.
        /// @param voice Active talkers and microphone state.
        /// @param icons Campaign cache shared by the backpack and the HUD.
        HUD(const session::Session& service, const campaign::Life& recovery, const campaign::Actors& characters, const campaign::Pause& pause, const radio::Status& voice, ItemArt& icons);

    private:
        /// @param painter Game canvas recorder.
        /// @param time Local scene clock.
        void Draw(foundry::ui::scene::Painter& painter, const foundry::ui::scene::FrameTime& time) override;

        ItemArt& art;                                        ///< Resident weapon and attachment thumbnails.
        const radio::Status& radio;                          ///< Active microphone and talkers.
        const campaign::Pause& pause;                        ///< Shared mission pause.
        const session::Session& network;                     ///< Borrowed while the campaign is active.
        const campaign::Actors& actors;                      ///< Current host stream.
        const campaign::Life& life;                          ///< Local revive and spectate state.
        std::array<campaign::Rescue, Capacity> helping = {}; ///< Local prediction for each downed teammate.
        SpectatorPanel watch;                                ///< Real button mappings for the current device.
        Callsigns names;                                     ///< In-game names, including seat numbers for duplicates.
    };
}
