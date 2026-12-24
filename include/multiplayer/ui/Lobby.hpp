#pragma once

#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/ui/Callsigns.hpp>

#include <foundry/events/EventBus.hpp>
#include <foundry/ui/screens/MenuPageScene.hpp>
#include <foundry/ui/screens/TitleMenuScene.hpp>

/// BLACK front-end integration.
namespace multiplayer::ui
{
    /// @param error Last server response or timeout.
    /// @return Status line for a pending guest.
    std::string_view Admission(JoinError error) noexcept;

    /// Connection settings kept between native page transitions.
    struct Lobby
    {
        /// Subscribes to both profile menus.
        /// @param service Campaign transport owned by the mod.
        /// @param life Local recovery and regroup requests.
        Lobby(API& service, campaign::Life& life);

        /// Enters the room after selecting a profile, saving or quitting.
        void Update();

        API& Network;                                    ///< Borrowed until shutdown.
        foundry::events::EventBus::Subscription Title;   ///< Title button edits.
        foundry::events::EventBus::Subscription Pause;   ///< Co-op pause actions.
        foundry::events::EventBus::Subscription Failure; ///< Host owns the team's retry.
        std::string Name;                                ///< Profile name read locally.
        std::string Return;                              ///< Movie to restore on Back.
        std::string Mission;                             ///< Original solo destination.
        std::string Address = "192.168.1.1";             ///< Last manual address.
        std::string Port = std::to_string(DefaultPort);  ///< Listening or target port.
        std::string Error;                               ///< Most recent connection error.

    private:
        /// @param front Native title page being replaced.
        /// @return Whether the multiplayer menu took over.
        bool Open(black::FrontEnd& front);

        bool returning = false; ///< Open the active room as soon as the title menu is ready.
    };

    /// Native multiplayer menus using BLACK's page animations, selection and prompts.
    class LobbyScene final : public foundry::ui::screens::MenuPageScene
    {
    public:
        /// Current step in the multiplayer menu.
        enum class Page
        {
            Main,   ///< Choose a session type.
            Browse, ///< Discovered LAN games.
            Direct, ///< IPv4 entry.
            Host,   ///< Listening port.
            Room    ///< Live roster.
        };

        /// @param state Settings shared across visits.
        /// @param destination Requested destination.
        LobbyScene(Lobby& state, Page destination);

        /// Keeps the room in control of the title movie during long waits.
        /// @param frontEnd Page shared with BLACK's title menu.
        void Prepare(black::FrontEnd& frontEnd) override;

    private:
        /// @param state Current settings.
        /// @param destination Destination.
        /// @return Initial layout in the title menu style.
        static foundry::ui::screens::MenuPageDesign Design(const Lobby& state, Page destination);
        /// @param target Destination.
        /// @return Whether the transition was accepted.
        bool Open(Page target);
        /// @param mode Session role.
        /// @param address Address to bind or dial.
        /// @return Whether the page accepted the request.
        bool Connect(Role mode, std::string_view address);
        /// Updates changing values and room membership.
        void Refresh();
        /// @param frontEnd Active title movie.
        /// @param row Selected button.
        /// @return Whether the action succeeded.
        bool Confirm(black::FrontEnd& frontEnd, std::size_t row) override;
        /// @param frontEnd Current movie.
        /// @return Whether navigation was accepted.
        bool GoBack(black::FrontEnd& frontEnd) override;
        /// @param frontEnd Current movie.
        /// @param input Native command.
        /// @param shortcut Footer shortcut if clicked.
        /// @return Whether the address editor consumed the input.
        bool HandleInput(black::FrontEnd& frontEnd, black::MenuInput input, std::optional<std::size_t> shortcut) override;
        /// @param time Page clock.
        /// @param input Native input including typed decimal digits.
        void Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input) override;
        /// @return Field at the selected row, or null for an ordinary button.
        std::string* Field();

        Lobby& lobby;               ///< Mod-owned state.
        Page current;               ///< Page type.
        std::size_t cursor = 0;     ///< Digit selected while editing.
        std::string saved;          ///< Original field, restored on cancel.
        Callsigns names;            ///< Roster labels matching the in-game HUD.
        std::vector<Offer> servers; ///< Stable snapshot of the displayed server addresses.
        float elapsed = 0;          ///< Seconds since the last roster update.
    };
}
