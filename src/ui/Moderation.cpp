#include <multiplayer/ui/LobbyScene.hpp>

#include <multiplayer/ui/Lobby.hpp>
#include <multiplayer/ui/RadioControl.hpp>
#include <multiplayer/ui/ScreenShare.hpp>

#include <foundry/ui/options/OptionCatalog.hpp>

#include <foundry/black/Black.hpp>

#include <algorithm>
#include <bit>
#include <format>

namespace multiplayer::ui
{
    namespace
    {
        using foundry::network::Fingerprint;

        /// @param room Snapshot used to draw the players list.
        /// @param index Occupied human seat index.
        /// @return Human seat, omitting a dedicated simulation and vacant seats.
        std::uint8_t MemberAt(const Room& room, std::size_t index)
        {
            for (std::uint8_t seat = room.FirstPlayer(); seat < room.RouteLimit(); ++seat)
                if ((room.Members & (1u << seat)) && index-- == 0)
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
        return RulesRow() + 1 + (room.Mode == Role::Host && lobby.Network.GetInvitation() ? 1 : 0);
    }

    bool LobbyScene::IsCurrent() const noexcept
    {
        const auto live = lobby.Network.GetRoom();
        return targetID && targetSlot < Capacity && targetSlot != live.Local && live.GetLocalPlayer() < Capacity &&
               (live.Members & live.Playable() & (1u << targetSlot)) && lobby.Network.GetParticipant(targetSlot) == targetID;
    }

    std::size_t LobbyScene::ManagementCount() const
    {
        switch (page)
        {
        case LobbyPage::Radio:
            return lobby.Radio.GetPage().Rows.size();
        case LobbyPage::Watch:
            return 5;
        case LobbyPage::Sharing:
            return 4;
        case LobbyPage::Player:
            if (room.Mode != Role::Host)
                return 3;
            return targetKey ? 5 : 4;
        case LobbyPage::Remove:
        case LobbyPage::Unban:
            return 2;
        case LobbyPage::Bans:
            return std::max<std::size_t>(1, lobby.Network.GetBans().size());
        default: {
            std::size_t count = 1 + std::popcount(static_cast<SeatMask>(room.Members & room.Playable()));
            if (room.Mode == Role::Host && lobby.Network.GetInvitation())
                count += fromPause ? 2 : 1;
            return count;
        }
        }
    }

    void LobbyScene::ShowManagement(LobbyPanel& panel)
    {
        panel.Details = {};
        if (page == LobbyPage::Radio || page == LobbyPage::Sharing || page == LobbyPage::Watch || page == LobbyPage::Player)
            return ShowMedia(panel);
        if (page == LobbyPage::Remove || page == LobbyPage::Unban)
        {
            panel.Rows[0].Label = "CANCEL";
            if (targetKey)
                DisplayKey(panel, *targetKey);
            panel.Title = targetName.empty() ? "LIFT BAN" : targetName;
            if (page == LobbyPage::Unban)
            {
                panel.Rows[1].Label = "ALLOW PLAYER";
                panel.Hint = "THIS PLAYER WILL BE ABLE TO JOIN AGAIN";
                return;
            }
            panel.Rows[1] = { banning ? "BAN PLAYER" : "KICK PLAYER", {}, IsCurrent() && room.Mode == Role::Host };
            if (IsCurrent())
                panel.Hint = banning ? "BLOCK THIS PLAYER UNTIL YOU LIFT THE BAN" : "KICKED PLAYERS CAN REJOIN";
            else
                panel.Hint = "PLAYER HAS LEFT";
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

        panel.Title = "MANAGE SQUAD";
        const std::size_t people = std::popcount(static_cast<SeatMask>(room.Members & room.Playable()));
        panel.Status = std::format("{} / {}", people, PlayerLimit);
        names.Update(lobby.Network);
        for (std::size_t i = 0; i < panel.Count; ++i)
        {
            auto& row = panel.Rows[i];
            const auto index = panel.First + i;
            if (index == 0)
            {
                row.Label = "SCREEN SHARE";
                if (sharing)
                    row.Value = "LIVE";
                else if (pending)
                    row.Value = "STARTING";
                if (selected == index)
                    panel.Hint = sourceStatus;
                continue;
            }
            const auto seat = MemberAt(room, index - 1);
            if (seat < Capacity)
            {
                row = { names.Get(seat), MediaStatus(seat), participants[seat] != 0 };
                if (row.Label.empty())
                    row.Label = seat == room.Local ? lobby.Name : "CONNECTING";
                if (index == selected)
                {
                    panel.Hint = seat == room.Local ? "SQUAD RADIO SETTINGS" : "VOLUME AND MUTE";
                    if (seat != room.Local && lobby.Share.IsSharing(seat))
                        panel.Hint = "VOLUME, MUTE AND WATCH SCREEN";
                }
            }
            else if (index == people + 1)
                row.Label = "BANNED PLAYERS";
            else if (const auto& link = lobby.Network.GetInvitation())
                row.Label = link->Token ? "COPY INVITE" : "COPY SERVER LINK";
        }
    }

    void LobbyScene::Manage(black::FrontEnd& frontEnd)
    {
        const auto live = lobby.Network.GetRoom();
        if (live.GetLocalPlayer() >= Capacity)
        {
            GoBack(frontEnd);
            return;
        }
        const bool host = live.Mode == Role::Host;
        if (page == LobbyPage::Players)
        {
            playerRow = selected;
            if (!selected)
                return Open(LobbyPage::Sharing);
            targetSlot = MemberAt(room, selected - 1);
            if (targetSlot == live.Local)
                return Open(LobbyPage::Radio);
            if (targetSlot < Capacity)
            {
                targetID = participants[targetSlot];
                if (IsCurrent())
                {
                    targetName = names.Get(targetSlot);
                    targetKey = host ? lobby.Network.GetKey(targetSlot) : std::nullopt;
                    return Open(LobbyPage::Player);
                }
                error = "PLAYER UNAVAILABLE";
            }
            else if (host && lobby.Network.GetInvitation())
            {
                const auto bansRow = 1u + std::popcount(static_cast<SeatMask>(room.Members & room.Playable()));
                if (selected == bansRow)
                    return Open(LobbyPage::Bans);
                return Transfer(true);
            }
        }
        else if (page == LobbyPage::Sharing || page == LobbyPage::Radio || page == LobbyPage::Watch)
            return AdjustManager(0);
        else if (page == LobbyPage::Player)
        {
            if (!IsCurrent())
                error = "PLAYER HAS LEFT";
            else if (selected < 3)
                return AdjustManager(0);
            else if (host && (selected == 3 || targetKey))
            {
                banning = selected == 4;
                return Open(LobbyPage::Remove);
            }
        }
        else if (!host)
            error = "HOST ONLY";
        else if (page == LobbyPage::Bans)
        {
            const auto bans = lobby.Network.GetBans();
            if (selected >= bans.size())
            {
                GoBack(frontEnd);
                return;
            }
            targetKey = bans[selected].Key;
            targetName = bans[selected].Name.empty() ? "" : Caption(bans[selected].Name);
            return Open(LobbyPage::Unban);
        }
        else if (selected == 0)
        {
            GoBack(frontEnd);
            return;
        }
        else if (page == LobbyPage::Remove)
        {
            if (!IsCurrent() || !lobby.Network.Remove(targetSlot, targetID, banning))
                error = "CANNOT REMOVE THIS PLAYER";
            else
            {
                Open(LobbyPage::Players);
                notice = banning ? "PLAYER BANNED" : "PLAYER REMOVED";
            }
        }
        else if (targetKey && lobby.Network.Unban(*targetKey))
        {
            Open(LobbyPage::Bans);
            notice = "BAN LIFTED";
        }
        else
            error = "CANNOT LIFT THIS BAN";
        Refresh();
    }
}
