#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <fstream>

namespace multiplayer::session
{
    namespace
    {
        constexpr std::size_t MaximumBans = 1024;                                           ///< Bound administrative work and local storage.
        constexpr std::size_t MaximumBytes = MaximumBans * (64 + sizeof(Player::Name) + 2); ///< Fingerprint, optional tab and callsign, CRLF.
        constexpr std::uint64_t NoticeTimeout = 1000;                                       ///< Time allowed to deliver the reason after removing a route.
    }

    bool Session::ReadBans()
    {
        if (banPath.empty())
            return true;
        std::error_code error;
        if (!std::filesystem::exists(banPath, error))
        {
            if (error)
                return false;
            bans.clear();
            return true;
        }
        if (!std::filesystem::is_regular_file(banPath, error) || std::filesystem::file_size(banPath, error) > MaximumBytes || error)
            return false;
        std::ifstream input(banPath, std::ios::binary);
        if (!input)
            return false;
        std::vector<BlockedPlayer> loaded;
        std::string line;
        while (std::getline(input, line))
        {
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            const auto split = line.find('\t');
            const auto key = net::Fingerprint::Parse(std::string_view(line).substr(0, split));
            if (!key || loaded.size() == MaximumBans || std::ranges::find(loaded, *key, &BlockedPlayer::Key) != loaded.end())
                return false;
            auto name = split == line.npos ? std::string() : line.substr(split + 1);
            if (name.size() >= sizeof(Player::Name) || !std::ranges::all_of(name, [](unsigned char c)
            {
                return c >= 32 && c < 127;
            }))
                return false;
            loaded.push_back({ *key, std::move(name) });
        }
        if (!input.eof() || input.bad())
            return false;
        bans = std::move(loaded);
        return true;
    }

    bool Session::SaveBans(std::vector<BlockedPlayer> proposed)
    {
        if (proposed.size() > MaximumBans)
            return false;
        if (!banPath.empty())
        {
            std::error_code error;
            if (banPath.has_parent_path())
                std::filesystem::create_directories(banPath.parent_path(), error);
            const auto suffix = net::AccessToken::Generate();
            if (!suffix || error)
                return false;
            auto temporary = banPath;
            temporary += "." + suffix->Text() + ".tmp";
            std::ofstream output(temporary, std::ios::binary);
            if (!output)
                return false;
            for (const auto& player : proposed)
            {
                output << player.Key.Text();
                if (!player.Name.empty())
                    output << '\t' << player.Name;
                output << '\n';
            }
            output.close();
            if (output)
                std::filesystem::rename(temporary, banPath, error);
            if (!output || error)
            {
                std::filesystem::remove(temporary, error);
                return false;
            }
        }
        bans = std::move(proposed);
        return true;
    }

    std::optional<net::Fingerprint> Session::GetKey(std::uint8_t slot) const noexcept
    {
        if (room.Mode != Role::Host || !slot || slot >= Capacity || !peers[slot].Link)
            return {};
        return peers[slot].Link->GetIdentity();
    }

    std::span<const BlockedPlayer> Session::GetBans() const noexcept
    {
        if (room.Mode != Role::Host || access == Access::LAN)
            return {};
        return bans;
    }

    bool Session::Unban(const net::Fingerprint& key)
    {
        if (room.Mode != Role::Host || access == Access::LAN)
            return false;
        auto proposed = bans;
        if (!std::erase_if(proposed, [&](const BlockedPlayer& player)
        {
            return player.Key == key;
        }))
            return false;
        return SaveBans(std::move(proposed));
    }

    bool Session::Remove(std::uint8_t slot, std::uint32_t participant, bool ban)
    {
        if (room.Mode != Role::Host || !slot || slot >= Capacity || !participant || peers[slot].ID != participant || !peers[slot].Link)
            return false;
        const auto link = *peers[slot].Link;
        if (ban)
        {
            const auto key = GetKey(slot);
            if (!key)
                return false;
            auto proposed = bans;
            proposed.push_back({ *key, peers[slot].Pose.Name.data() });
            if (!SaveBans(std::move(proposed)))
                return false;
        }
        // Revoke control before sending the reason. A slow or uncooperative
        // client cannot retain an operator grant or move its previous actor.
        Clear(slot);
        rosterPending = room.Guests();
        // Withdraw the mapping from local subscribers before dispatch can resume.
        // The underlying connection can remain open briefly to deliver the notice.
        UpdateContext();
        Deny(link, ban ? JoinError::Banned : JoinError::Kicked);
        return true;
    }

    void Session::Deny(const net::Connection& peer, JoinError reason)
    {
        protocol::Removal message;
        message.Reason = reason;
        if (peer.Send(message, net::Transport::TCP))
        {
            auto position = std::ranges::find_if(pending, [&](const Candidate& candidate)
            {
                return candidate.Peer && candidate.Peer->GetID() == peer.GetID();
            });
            if (position == pending.end())
                position = std::ranges::find_if(pending, [](const Candidate& candidate)
                {
                    return !candidate.Peer;
                });
            if (position != pending.end())
            {
                *position = { peer, now + NoticeTimeout, true, false };
                return;
            }
        }
        registration.Disconnect(peer);
    }
}
