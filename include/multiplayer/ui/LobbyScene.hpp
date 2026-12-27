#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/Rules.hpp>
#include <multiplayer/ui/Callsigns.hpp>
#include <multiplayer/ui/LobbyView.hpp>

#include <foundry/ui/PageScene.hpp>

#include <vector>

namespace multiplayer::ui
{
    struct Lobby;

    /// Steps within BLACK's multiplayer front end.
    enum class LobbyPage
    {
        Main,     ///< Host, search, connect or change callsign.
        Host,     ///< Select a listening port.
        Browse,   ///< Discovered LAN games.
        Direct,   ///< Enter an IPv4 endpoint.
        Room,     ///< Live roster.
        Operator, ///< Delegated mission controls.
        Rules     ///< Authoritative server settings.
    };

    /// A single front-end page owns the room browser, draft input and navigation.
    class MULTIPLAYER_API LobbyScene final : public foundry::ui::PageScene
    {
    public:
        /// @param state Settings shared across visits.
        /// @param destination Requested step.
        LobbyScene(Lobby& state, LobbyPage destination);

        /// Disable the idle movie from the first frame.
        /// @param frontEnd Page shared with BLACK's title menu.
        void Prepare(black::FrontEnd& frontEnd) override;
        /// @param frontEnd Active campaign front end.
        void FrontEndUpdate(black::FrontEnd& frontEnd) override;
        /// @return Whether a fade must finish before the next scene.
        bool Release() override;
        /// @return Whether the scene finished fading out.
        bool IsPlayedOut() const override;

    private:
        using Field = EndpointEntry::Field; ///< Editable part of the server endpoint.

        /// @param time Native frame time.
        /// @param input Pointer and text entry.
        void Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input) override;
        /// @param destination New menu step.
        void Open(LobbyPage destination);
        /// @param frontEnd Title menu to resume when leaving.
        void GoBack(black::FrontEnd& frontEnd);
        /// @param frontEnd Active title menu.
        void Confirm(black::FrontEnd& frontEnd);
        /// @param mode Network operation.
        void Connect(Role mode);
        /// @param direction Scroll direction.
        void Step(int direction);
        /// @return Number of menu entries.
        std::size_t Count() const;
        /// @return Whether the room or LAN list changed.
        bool Poll();
        /// @param panel Destination of the current roster.
        void Roster(LobbyPanel& panel);
        /// @param panel Native menu controls for a delegated operator.
        void ShowOperator(LobbyPanel& panel) const;
        /// @param direction Change a selection, or submit the focused operator action when zero.
        void OperatorAction(int direction);
        /// @param panel Page showing room permissions and individual pickup settings.
        void ShowRules(LobbyPanel& panel) const;
        /// @param direction Step backward or forward through the possible settings.
        void AdjustRule(int direction);
        /// Update labels after a menu, draft or network change.
        void Refresh();

        /// @param field Requested setting.
        /// @return Stored value before editing.
        std::string& Value(Field field) const;
        /// @param field Setting to edit.
        void Edit(Field field);
        /// @param apply Whether to validate and save the draft.
        void Finish(bool apply);
        /// @param input Current frame of captured editor input.
        void Type(foundry::ui::scene::SceneInput& input);
        /// @param command Controller key or typed control character.
        void Command(char command);

        Lobby& lobby;                                          ///< Settings and transport outlive the page.
        LobbyView view;                                        ///< Native scene controls.
        LobbyPage page;                                        ///< Current step.
        std::optional<EndpointEntry> entry;                    ///< Captured field.
        std::size_t selected = 0;                              ///< Focused row.
        std::size_t first = 0;                                 ///< Scroll offset.
        std::size_t key = 0;                                   ///< Focused keypad button.
        std::string_view error;                                ///< Validation or transport feedback.
        std::vector<Offer> servers;                            ///< Snapshot displayed to the operator.
        Callsigns names;                                       ///< Stable party labels.
        bool fromPause = false;                                ///< Return to the in-mission menu without closing the room.
        std::optional<ServerRules> rules;                      ///< Last rendered host settings.
        Room room;                                             ///< Last rendered room state.
        std::uint8_t level = 0;                                ///< Selected disc resource on the operator page.
        std::uint8_t difficulty = 0;                           ///< Selected retail difficulty on the operator page.
        std::array<std::uint32_t, Capacity> participants = {}; ///< Last displayed slot owners.
        float elapsed = 0.f;                                   ///< Time since polling the room.
        float opacity = 1.f;                                   ///< Menu fade.
        bool leaving = false;                                  ///< Releasing the title movie.
        bool dragging = false;                                 ///< Mouse selection began in the draft.
    };
}
