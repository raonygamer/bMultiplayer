#include <multiplayer/ui/LobbyScene.hpp>

#include <multiplayer/ui/Lobby.hpp>

#include <foundry/black/Black.hpp>

#include <algorithm>
#include <bit>
#include <format>

namespace multiplayer::ui
{
    namespace
    {
        using Sound = black::FrontEnd::Sound; ///< Native menu cues.
        using foundry::network::Fingerprint;

        /// @param room Snapshot used to draw the players list.
        /// @param index Visible guest index.
        /// @return Seat of a guest, or Unassigned for a command row.
        std::uint8_t Guest(const Room& room, std::size_t index)
        {
            for (std::uint8_t seat = 1; seat < room.RouteLimit(); ++seat)
                if ((room.Guests() & (1u << seat)) && index-- == 0)
                    return seat;
            return Unassigned;
        }

        /// @param key Full installation fingerprint.
        /// @return Readable ends of a key for row labels. Never used for authorization.
        std::string ShortKey(const Fingerprint& key)
        {
            const auto text = key.Text();
            return Caption(text.substr(0, 8)) + " / " + Caption(text.substr(text.size() - 8));
        }

        /// @param panel Page for a single guest or blocked identity.
        /// @param key Authenticated installation fingerprint.
        void DisplayKey(LobbyPanel& panel, const Fingerprint& key)
        {
            const auto text = key.Text();
            panel.Status = "PLAYER KEY";
            for (std::size_t i = 0; i < 4; ++i)
                panel.Details[i].Label = Caption(text.substr(i * 16, 16));
        }
    }

    std::size_t LobbyScene::PlayersRow() const
    {
        return lobby.Network.GetInvitation() ? 3 : 2;
    }

    std::size_t LobbyScene::ManagementCount() const
    {
        switch (page)
        {
        case LobbyPage::Player:
            return targetKey ? 3 : 2;
        case LobbyPage::Unban:
            return 2;
        case LobbyPage::Bans:
            return std::max<std::size_t>(1, lobby.Network.GetBans().size());
        default:
            std::size_t count = std::popcount(room.Guests());
            if (lobby.Network.GetInvitation())
                count += fromPause ? 2 : 1;
            return std::max<std::size_t>(1, count);
        }
    }

    void LobbyScene::ShowManagement(LobbyPanel& panel)
    {
        panel.Details = {};
        if (page == LobbyPage::Player || page == LobbyPage::Unban)
        {
            panel.Rows[0].Label = "CANCEL";
            if (targetKey)
                DisplayKey(panel, *targetKey);
            if (page == LobbyPage::Unban)
            {
                panel.Title = targetName.empty() ? "LIFT BAN" : targetName;
                panel.Rows[1].Label = "ALLOW PLAYER";
                panel.Hint = "THIS KEY WILL BE ABLE TO JOIN AGAIN";
                return;
            }
            panel.Title = targetName;
            panel.Rows[1].Label = "KICK PLAYER";
            if (targetKey)
                panel.Rows[2].Label = "BAN PLAYER";
            else
            {
                panel.Status = "LAN";
                panel.Details[0] = { "SEAT", std::to_string(targetSlot) };
            }
            panel.Hint = selected == 2 ? "BLOCK THIS KEY UNTIL YOU LIFT THE BAN" : "KICKED PLAYERS CAN REJOIN";
            if (lobby.Network.GetParticipant(targetSlot) != targetID)
            {
                panel.Hint = "PLAYER HAS LEFT";
                panel.Rows[1].Enabled = panel.Rows[2].Enabled = false;
            }
            return;
        }

        const auto bans = lobby.Network.GetBans();
        if (page == LobbyPage::Bans)
        {
            panel.Title = "BANNED PLAYERS";
            if (bans.empty())
            {
                panel.Rows[0].Label = "BACK";
                panel.Hint = "NO BANNED PLAYERS";
                return;
            }
            for (std::size_t i = 0; i < panel.Count; ++i)
            {
                const auto& ban = bans[panel.First + i];
                panel.Rows[i].Label = ban.Name.empty() ? ShortKey(ban.Key) : Caption(ban.Name);
                if (!ban.Name.empty())
                    panel.Rows[i].Value = Caption(ban.Key.Text().substr(0, 8));
            }
            DisplayKey(panel, bans[selected].Key);
            panel.Hint = "SELECT A KEY TO LIFT ITS BAN";
            return;
        }

        panel.Title = "MANAGE PLAYERS";
        panel.Status = "SERVER";
        const std::size_t guests = std::popcount(room.Guests());
        panel.Details[0] = { "GUESTS", std::to_string(guests) };
        const auto& link = lobby.Network.GetInvitation();
        if (link)
        {
            panel.Details[1] = { "BANNED", std::to_string(bans.size()) };
            panel.Details[2] = { "LINK", link->Server.Text() };
            panel.Details[3] = { "PORT", std::to_string(link->Server.Port) };
        }
        names.Update(lobby.Network);
        for (std::size_t i = 0; i < panel.Count; ++i)
        {
            const auto index = panel.First + i;
            auto& row = panel.Rows[i];
            const auto seat = Guest(room, index);
            if (seat < Capacity)
            {
                row = { names.Get(seat), std::format("SEAT {}", seat), participants[seat] != 0 };
                if (row.Label.empty())
                    row.Label = "CONNECTING";
            }
            else if (!link)
                row.Label = "BACK";
            else if (index == guests)
                row.Label = "BANNED PLAYERS";
            else
                row.Label = link->Token ? "COPY INVITE" : "COPY SERVER LINK";
        }
        if (selected < guests)
            panel.Hint = link ? "SELECT A GUEST TO KICK OR BAN" : "SELECT A GUEST TO KICK";
        else if (link && selected == guests)
            panel.Hint = "REVIEW BLOCKED KEYS";
        else if (!link)
            panel.Hint = "NO GUESTS CONNECTED";
    }

    void LobbyScene::Manage(black::FrontEnd& frontEnd)
    {
        if (lobby.Network.GetRoom().Mode != Role::Host)
            return GoBack(frontEnd);
        if (page == LobbyPage::Players)
        {
            targetSlot = Guest(room, selected);
            if (targetSlot < Capacity)
            {
                targetID = participants[targetSlot];
                if (targetID && targetID == lobby.Network.GetParticipant(targetSlot))
                {
                    targetName = names.Get(targetSlot);
                    targetKey = lobby.Network.GetKey(targetSlot);
                    Open(LobbyPage::Player);
                    return;
                }
                error = "PLAYER UNAVAILABLE";
            }
            else if (!lobby.Network.GetInvitation())
                return GoBack(frontEnd);
            else if (selected == static_cast<std::size_t>(std::popcount(room.Guests())))
                return Open(LobbyPage::Bans);
            else
                return Transfer(true);
        }
        else if (page == LobbyPage::Bans)
        {
            const auto bans = lobby.Network.GetBans();
            if (selected >= bans.size())
                return GoBack(frontEnd);
            targetKey = bans[selected].Key;
            targetName = bans[selected].Name.empty() ? "" : Caption(bans[selected].Name);
            return Open(LobbyPage::Unban);
        }
        else if (selected == 0)
            return GoBack(frontEnd);
        else if (page == LobbyPage::Player)
        {
            const bool ban = selected == 2;
            if (!lobby.Network.Remove(targetSlot, targetID, ban))
                error = "CANNOT REMOVE THIS PLAYER";
            else
            {
                Open(LobbyPage::Players);
                notice = ban ? "PLAYER BANNED" : "PLAYER REMOVED";
            }
        }
        else if (targetKey && lobby.Network.Unban(*targetKey))
        {
            Open(LobbyPage::Bans);
            notice = "BAN LIFTED";
        }
        else
            error = "CANNOT LIFT THIS BAN";
        if (!error.empty())
            Play(Sound::Cancel);
        Refresh();
    }
}
