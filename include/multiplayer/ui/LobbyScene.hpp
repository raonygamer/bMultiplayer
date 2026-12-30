#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/Rules.hpp>
#include <multiplayer/session/Invitation.hpp>
#include <multiplayer/ui/Callsigns.hpp>
#include <multiplayer/ui/LobbyView.hpp>

#include <foundry/host/platform/Clipboard.hpp>
#include <foundry/ui/PageScene.hpp>

#include <vector>

namespace multiplayer::ui
{
    struct Lobby;

    /// Steps within BLACK's multiplayer front end.
    enum class LobbyPage
    {
        Main,     ///< Host, search, connect or change callsign.
        Host,     ///< Choose access and endpoint.
        Browse,   ///< Discovered LAN games.
        Direct,   ///< Enter an IPv4 endpoint.
        Room,     ///< Live roster.
        Players,  ///< All people in the squad, local sharing controls and moderation.
        Watch,    ///< Video, sound or both from a specific stream.
        Player,   ///< Local sound and viewing controls for a particular participant.
        Remove,   ///< Confirm removal or a ban on the selected occupant.
        Sharing,  ///< Source, optional sound, resolution and frame rate.
        Radio,    ///< Personal microphone and listening settings.
        Bans,     ///< Blocked installation keys.
        Unban,    ///< Confirm restoring access to one key.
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
        /// @return Whether the native page may replace this one.
        bool IsPlayedOut() const override;

    private:
        /// @param painter Native menu canvas.
        /// @param time Frame timing.
        void Draw(foundry::ui::scene::Painter& painter, const foundry::ui::scene::FrameTime& time) override;

        using Field = EndpointEntry::Field; ///< Editable part of the server endpoint.

        /// @param time Native frame time.
        /// @param input Pointer and text entry.
        void Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input) override;
        /// @param destination New menu step.
        void Open(LobbyPage destination);
        /// @param frontEnd Title menu to resume when leaving.
        /// @return Whether the previous step accepted navigation.
        bool GoBack(black::FrontEnd& frontEnd);
        /// @param frontEnd Active title menu.
        /// @return Whether this choice was accepted.
        bool Confirm(black::FrontEnd& frontEnd);
        /// @return Row occupied by host-controlled rules on this side of the room.
        std::size_t RulesRow() const noexcept;
        /// @param mode Network operation.
        void Connect(Role mode);
        /// @param direction Cycle between LAN, private and public hosting.
        void ChooseAccess(int direction);
        /// @param panel Host access and address choices.
        void ShowHost(LobbyPanel& panel) const;
        /// @return Whether this page accepts pasting an invitation from the keyboard.
        bool CanPaste() const noexcept;
        /// @param copy Send the active host link to the clipboard or join a pasted link.
        void Transfer(bool copy);
        /// Handle a completed asynchronous clipboard request.
        void CompleteTransfer();
        /// @return True if the draft is valid for the current editor.
        bool ApplyDraft();
        /// @return Index of the player management action in the host room.
        std::size_t PlayersRow() const;
        /// @return Number of options on the current management page.
        std::size_t ManagementCount() const;
        /// @param panel Guest management or confirmation page.
        void ShowManagement(LobbyPanel& panel);
        /// @param frontEnd Pause or title menu to return to.
        void Manage(black::FrontEnd& frontEnd);
        /// @param panel Local radio, peer audio or screen-sharing page.
        void ShowMedia(LobbyPanel& panel) const;
        /// @param direction Step to the previous or next setting, zero to confirm.
        void AdjustManager(int direction);
        /// @param seat Participant with a live voice or screen.
        /// @return Short state for the player's row.
        std::string MediaStatus(std::uint8_t seat) const;
        /// @return True if the selected participant still owns the seat shown in the list.
        bool IsCurrent() const noexcept;
        /// @param direction Scroll direction.
        void Step(int direction);
        /// @return Chat precedes the host's final Close Server command.
        std::size_t ChatRow() const;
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
        std::string& Value(Field field);
        /// @param field Setting to edit.
        void Edit(Field field);
        /// @param apply Whether to validate and save the draft.
        void Finish(bool apply);
        /// @param input Current frame of captured editor input.
        void Type(foundry::ui::scene::SceneInput& input);
        /// @param command Controller key or typed control character.
        void Command(char command);

        Lobby& lobby;                                                  ///< Settings and transport outlive the page.
        const bool fromPause;                                          ///< Return to the in-mission menu without closing the room.
        LobbyView view;                                                ///< Native scene controls.
        LobbyPage page;                                                ///< Current step.
        session::Hosting hosting;                                      ///< Options for the room being created.
        std::string advertised;                                        ///< Link address with optional forwarded port.
        std::shared_ptr<foundry::host::platform::Clipboard> clipboard; ///< Canceled when the scene changes.
        bool pasteHeld = false;                                        ///< Suppress the native Back action until the paste chord releases.
        bool copying = false;                                          ///< Distinguish a copy result from pasted input.
        bool focusOffer = false;                                       ///< Focus the first available room until the user navigates.
        std::string_view notice;                                       ///< Non-error status after a clipboard or server action.
        std::uint8_t targetSlot = Unassigned;                          ///< Seat selected on the players page.
        std::uint32_t targetID = 0;                                    ///< Confirm only for this connection incarnation.
        std::string targetName;                                        ///< Callsign as shown before entering the confirmation page.
        std::optional<foundry::network::Fingerprint> targetKey;        ///< Full key for ban confirmation.
        std::optional<EndpointEntry> entry;                            ///< Captured field.
        std::size_t selected = 0;                                      ///< Focused row.
        std::size_t first = 0;                                         ///< Scroll offset.
        std::size_t key = 0;                                           ///< Focused keypad button.
        std::string_view error;                                        ///< Validation or transport feedback.
        std::vector<Offer> servers;                                    ///< Snapshot displayed to the operator.
        Callsigns names;                                               ///< Stable party labels.
        std::optional<ServerRules> rules;                              ///< Last rendered host settings.
        Room room;                                                     ///< Last rendered room state.
        std::uint8_t level = 0;                                        ///< Selected disc resource on the operator page.
        std::uint8_t difficulty = 0;                                   ///< Selected retail difficulty on the operator page.
        std::array<std::uint32_t, Capacity> participants = {};         ///< Last displayed slot owners.
        float elapsed = 0.f;                                           ///< Time since polling the room.
        std::size_t playerRow = 0;                                     ///< Return to the same row in the squad.
        SeatMask talking = 0;                                          ///< Last displayed remote voice activity.
        SeatMask muted = 0;                                            ///< Local chat and voice mutes.
        SeatMask audible = 0;                                          ///< Broadcasts that include audio.
        SeatMask watched = 0;                                          ///< Currently subscribed sources.
        SeatMask shared = 0;                                           ///< Current remote broadcasts.
        std::string sourceStatus;                                      ///< Last visible sharing state.
        bool sharing = false;                                          ///< Local capture is running.
        bool pending = false;                                          ///< A consent prompt is open.
        bool viewing = false;                                          ///< The screen viewer owns input.
        bool floating = false;                                         ///< Preferred playback layout for the selected peer.
        bool audio = false;                                            ///< Explicit source audio consent for one broadcast.
        bool banning = false;                                          ///< Removal confirmation also blocks future admission.
        float opacity = 0.f;                                           ///< Enter and leave animation using the native front-end clock.
        bool leaving = false;                                          ///< Releasing the title movie.
        bool dragging = false;                                         ///< Mouse selection began in the draft.
    };
}
