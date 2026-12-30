#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>
#include <multiplayer/ui/EndpointEntry.hpp>

#include <foundry/ui/screens/MovieStage.hpp>

#include <array>
#include <optional>

namespace multiplayer::ui
{
    /// Optional controls beside a native menu command.
    struct LobbyRow
    {
        std::string Label;   ///< Action, field name or server name.
        std::string Value;   ///< Editable text or server endpoint.
        bool Enabled = true; ///< Whether a server is available.
        bool Field = false;  ///< Editable text input.
        int Volume = -1;     ///< Optional gain slider, measured in percent.
    };

    /// Visible part of the current menu.
    struct LobbyPanel
    {
        static constexpr std::size_t Lines = 9;    ///< Scroll longer server lists.
        std::array<LobbyRow, Lines> Rows;          ///< First through last visible row.
        std::size_t First = 0;                     ///< Index of the top row in the full list.
        std::size_t Count = 0;                     ///< Number of visible rows.
        std::size_t Selected = 0;                  ///< Absolute menu index.
        std::string Title;                         ///< Left column heading.
        std::string Status;                        ///< Right column heading.
        std::string Hint;                          ///< Context or validation feedback.
        bool Alert = false;                        ///< Emphasize an error.
        bool CompactValues = false;                ///< Leave room for rule names beside short values.
        bool Roster = false;                       ///< Show occupied and available seats.
        std::array<LobbyRow, PlayerLimit> Details; ///< Settings or room members.
        std::uint8_t Local = Unassigned;           ///< Highlight the local player.
    };

    /// Grid of controller keys for one type of text field.
    struct MULTIPLAYER_API EntryPad
    {
        std::string_view Keys; ///< One byte per key, including editing commands.
        std::size_t Columns;   ///< Buttons per row.
        /// @param field Type of text the user is editing.
        /// @return Smallest useful rectangular keyboard for this field.
        static EntryPad For(EndpointEntry::Field field) noexcept;
    };

    /// Clickable parts of the lobby.
    enum class LobbyTarget
    {
        None,   ///< Outside a control.
        Row,    ///< Field, command or server.
        Key,    ///< Entry keypad.
        Back,   ///< Return or cancel editing.
        Confirm ///< Activate or save.
    };

    /// Layout, pointer picking and text metrics shared by all campaign pages.
    class MULTIPLAYER_API LobbyView
    {
    public:
        /// @param nodes Tree owned by the front-end page.
        /// @param mission Draw over the live camera, which can include bright fog or flashes.
        LobbyView(foundry::ui::scene::NodeTree& nodes, bool mission);

        /// @param panel Current commands and party information.
        /// @param draft Active text edit, if any.
        /// @param key Focused controller key.
        void Show(const LobbyPanel& panel, const std::optional<EndpointEntry>& draft, std::size_t key);
        /// Refit on layout changes and blink the caret.
        /// @param delta Elapsed seconds.
        void Update(float delta);
        /// @param point Canvas pointer.
        /// @param index Receives the absolute row or keypad index.
        /// @return Visible control under the pointer.
        LobbyTarget TargetAt(foundry::ui::scene::Point point, std::size_t& index) const;
        /// @param point Pointer over the receive level meter.
        /// @return Requested percentage, or -1 outside the visible meter.
        int VolumeAt(foundry::ui::scene::Point point) const;
        /// @param point Pointer in the text field.
        /// @return Insertion index closest to the pointer.
        std::size_t GetPosition(foundry::ui::scene::Point point) const;

    private:
        using NodeID = foundry::ui::scene::NodeID; ///< Handle of a lobby scene element.

        /// One item in the menu or status list.
        struct Line
        {
            NodeID Box;   ///< Background and bounds.
            NodeID Label; ///< Row title.
            NodeID Value; ///< Secondary text.
        };

        /// @param node Text to fit.
        /// @param size Unconstrained size.
        void Fit(NodeID node, float size);
        /// @param pad Current key set.
        /// @param selected Focused key.
        void ShowPad(EntryPad pad, std::size_t selected);
        /// @param position Insertion index in the draft.
        /// @return Width before this character.
        float Offset(std::size_t position) const;
        /// Align the caret and selection to the fitted text.
        void FitEntry();

        foundry::ui::scene::NodeTree& tree;        ///< Page-owned nodes.
        const bool inMission;                      ///< Use stronger contrast over live scenery.
        NodeID back;                               ///< Return to the parent page or cancel text entry.
        NodeID confirm;                            ///< Accept the focused row or finish text entry.
        NodeID section;                            ///< Menu column which grows for longer settings and fields.
        NodeID meter;                              ///< Personal voice gain control.
        NodeID marked;                             ///< Current menu selector.
        float scan = 0.f;                          ///< Time in the native focus-change animation.
        NodeID heading;                            ///< Action column.
        NodeID status;                             ///< Status column.
        NodeID hint;                               ///< Guidance and errors.
        NodeID details;                            ///< Status container.
        NodeID keypad;                             ///< Entry controls.
        NodeID field;                              ///< Text node being edited.
        std::array<Line, LobbyPanel::Lines> rows;  ///< Menu.
        std::array<Line, PlayerLimit> info;        ///< Settings or seats.
        std::array<NodeID, 7> keyRows;             ///< At most seven lines.
        std::array<std::array<NodeID, 6>, 7> keys; ///< At most six columns.
        NodeID caret;                              ///< Active insertion point.
        NodeID selection;                          ///< Highlight under selected text.
        std::size_t first = 0;                     ///< Scroll origin.
        std::size_t visible = 0;                   ///< Rows in use.
        std::size_t columns = 0;                   ///< Active keypad width.
        std::size_t cursor = 0;                    ///< Active end of selection.
        std::size_t anchor = 0;                    ///< Fixed end of selection.
        float elapsed = 0.f;                       ///< Caret phase.
        float width = 0.f;                         ///< Last fitted list width.
        bool changed = true;                       ///< Text or layout needs measuring.
    };
}
