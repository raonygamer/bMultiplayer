#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/session/Session.hpp>
#include <multiplayer/ui/ChatControl.hpp>

#include <foundry/events/EventBus.hpp>
#include <foundry/ui/screens/TitleMenuScene.hpp>

/// BLACK front-end integration.
namespace multiplayer::ui
{
    class RadioControl;
    class ScreenShare;

    /// @param error Last server response or timeout.
    /// @return Status line for a pending guest.
    MULTIPLAYER_API std::string_view Admission(JoinError error) noexcept;

    /// Connection settings kept between native page transitions.
    struct MULTIPLAYER_API Lobby
    {
        /// Subscribes to both profile menus.
        /// @param service Campaign transport owned by the mod.
        /// @param life Local recovery and regroup requests.
        /// @param settings Host preferences and synchronized room rules.
        /// @param radio Local voice controls and sound levels.
        /// @param share Consent and playback controls for this room.
        Lobby(session::Session& service, campaign::Life& life, campaign::RoomSettings& settings, RadioControl& radio, ScreenShare& share);

        /// Enters the room after selecting a profile, saving or quitting.
        void Update();

        campaign::RoomSettings& Settings;                ///< Rules for this room.
        session::Session& Network;                       ///< Borrowed until shutdown.
        RadioControl& Radio;                             ///< Same choices in the lobby and the pause menu.
        ScreenShare& Share;                              ///< Owns capture across page transitions.
        ChatControl Chat;                                ///< Chat input for the menu and the mission.
        foundry::events::EventBus::Subscription Title;   ///< Title button edits.
        foundry::events::EventBus::Subscription Pause;   ///< Co-op pause actions.
        foundry::events::EventBus::Subscription Failure; ///< Host owns the team's retry.
        std::string Name;                                ///< Current callsign.
        std::string Region;                              ///< Local campaign release.
        std::string Return;                              ///< Movie to restore on Back.
        std::string Mission;                             ///< Original solo destination.
        std::string Address;                             ///< Last manual address.
        std::string Port = std::to_string(DefaultPort);  ///< Listening or target port.

    private:
        /// @param front Native title page being replaced.
        /// @return Whether the multiplayer menu took over.
        bool Open(black::FrontEnd& front);

        std::string profile;    ///< Last title profile, before callsign edits.
        bool returning = false; ///< Open the active room as soon as the title menu is ready.
    };
}
