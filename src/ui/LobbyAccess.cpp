#include <multiplayer/ui/LobbyScene.hpp>

#include <multiplayer/ui/Lobby.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/Black.hpp>

#include <format>
#include <utility>

namespace multiplayer::ui
{
    namespace
    {
        using foundry::host::platform::Clipboard;
        using session::Access;
        using Sound = black::FrontEnd::Sound; ///< Native menu cues.

        /// @param mode Selected room access policy.
        /// @return Short menu label.
        std::string_view AccessName(Access mode)
        {
            switch (mode)
            {
            case Access::LAN:
                return "LAN";
            case Access::Invite:
                return "INVITE ONLY";
            case Access::Public:
                return "PUBLIC";
            }
            return {};
        }
    }

    void LobbyScene::ChooseAccess(int direction)
    {
        constexpr std::array Modes = { Access::LAN, Access::Invite, Access::Public }; ///< In order of the access selector.
        const auto current = static_cast<std::size_t>(hosting.Mode);
        hosting.Mode = Modes[(current + (direction > 0 ? 1 : Modes.size() - 1)) % Modes.size()];
        if (hosting.Mode == Access::LAN)
        {
            hosting.Advertise.clear();
            hosting.Port = 0;
            advertised.clear();
        }
        error = {};
        Play(Sound::Scroll);
        Refresh();
    }

    void LobbyScene::ShowHost(LobbyPanel& panel) const
    {
        const bool lan = hosting.Mode == Access::LAN;
        panel.Title = "CREATE SERVER";
        panel.Rows[0].Label = "START SERVER";
        panel.Rows[1] = { "ACCESS", std::string(AccessName(hosting.Mode)) };
        panel.Rows[2] = { "PORT", lobby.Port, true, true };
        if (!lan)
            panel.Rows[3] = { "LINK ADDRESS", advertised.empty() ? "AUTOMATIC" : advertised, true, true };
        panel.Details[3] = { "ENCRYPTION", lan ? "OFF" : "ON" };
        if (selected == 2)
            panel.Hint = "TCP AND UDP USE THE SAME PORT";
        else if (selected == 3)
            panel.Hint = "FOR INTERNET PLAY ENTER YOUR PUBLIC IP AND PORT";
        else if (lan)
            panel.Hint = "VISIBLE ON YOUR LOCAL NETWORK";
        else if (hosting.Mode == Access::Invite)
            panel.Hint = "ONLY PLAYERS WITH A PRIVATE INVITE CAN JOIN";
        else
            panel.Hint = "ANYONE WITH THE SERVER LINK CAN JOIN";
    }

    bool LobbyScene::ApplyDraft()
    {
        const auto field = entry->GetField();
        if (page != LobbyPage::Host || field != Field::Address)
            return entry->Apply(Value(field), lobby.Port);

        // The external port advertised by a forwarding rule may be different
        // from the one bound locally. Blank input restores automatic routing.
        std::string address;
        std::string port;
        if (!entry->Text().empty() && !entry->Apply(address, port))
            return false;
        hosting.Advertise = address;
        hosting.Port = EndpointEntry::Port(port).value_or(0);
        advertised = port.empty() ? address : std::format("{}:{}", address, port);
        return true;
    }

    void LobbyScene::Connect(Role mode)
    {
        if (lobby.Network.GetRoom().Mode == Role::Discover)
            lobby.Network.Stop();
        const auto port = EndpointEntry::Port(lobby.Port);
        error = {};
        if (!port)
            error = "CHECK THE PORT";
        else if (mode == Role::Host)
        {
            if (!lobby.Network.Host("0.0.0.0", *port, lobby.Name, hosting))
                error = hosting.Mode == Access::LAN ? "CANNOT OPEN THIS PORT" : "CHECK THE PORT, LINK ADDRESS AND SERVER KEYS";
        }
        else if (mode == Role::Discover)
        {
            if (!lobby.Network.Start(mode, "255.255.255.255", *port, lobby.Name))
                error = "LAN SEARCH UNAVAILABLE";
        }
        else if (lobby.Address.empty())
        {
            error = "ENTER A SERVER ADDRESS";
            selected = 0;
        }
        else if (!foundry::network::IsLANAddress(lobby.Address))
            error = "USE A SERVER LINK FOR INTERNET PLAY";
        else if (!lobby.Network.Start(mode, lobby.Address, *port, lobby.Name))
            error = "CANNOT CONNECT";
        if (error.empty())
        {
            Open(mode == Role::Discover ? LobbyPage::Browse : LobbyPage::Room);
            return;
        }
        if (page == LobbyPage::Browse)
        {
            const auto reason = error;
            Open(LobbyPage::Direct);
            error = reason;
        }
        Play(Sound::Cancel);
        Refresh();
    }

    bool LobbyScene::CanPaste() const noexcept
    {
        return page == LobbyPage::Main || page == LobbyPage::Direct || page == LobbyPage::Browse;
    }

    void LobbyScene::Transfer(bool copy)
    {
        if (clipboard)
            return;
        error = notice = {};
        copying = copy;
        auto* window = foundry::GetHost().Window;
        if (copy)
        {
            if (const auto& link = lobby.Network.GetInvitation())
                clipboard = Clipboard::Copy(window, link->Text());
        }
        else
            clipboard = Clipboard::Paste(window, session::Invitation::Limit);
        if (!clipboard)
        {
            error = "CLIPBOARD UNAVAILABLE";
            Play(Sound::Cancel);
        }
        else
            notice = copy ? "COPYING LINK" : "READING INVITE";
        Refresh();
    }

    void LobbyScene::CompleteTransfer()
    {
        if (!clipboard || clipboard->GetState() == Clipboard::State::Pending)
            return;
        const auto request = std::move(clipboard);
        notice = {};
        if (request->GetState() != Clipboard::State::Done)
            error = copying ? "COULD NOT COPY THE LINK" : "COPY AN INVITE OR SERVER LINK FIRST";
        else if (copying)
        {
            notice = lobby.Network.GetAccess() == Access::Invite ? "PRIVATE INVITE COPIED" : "SERVER LINK COPIED";
            Refresh();
            return;
        }
        else if (const auto link = session::Invitation::Parse(request->GetText()))
        {
            if (lobby.Network.GetRoom().Mode == Role::Discover)
                lobby.Network.Stop();
            if (lobby.Network.Join(*link, lobby.Name))
            {
                lobby.Address = link->Server.Text();
                lobby.Port = std::to_string(link->Server.Port);
                Open(LobbyPage::Room);
                return;
            }
            if (page == LobbyPage::Browse)
                Open(LobbyPage::Main);
            error = "CANNOT OPEN THE PROTECTED CONNECTION";
        }
        else
            error = "COPY THE COMPLETE INVITE OR SERVER LINK";
        Play(Sound::Cancel);
        Refresh();
    }
}
