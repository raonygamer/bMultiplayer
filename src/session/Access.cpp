#include <multiplayer/session/Session.hpp>

#include <utility>

namespace multiplayer::session
{
    bool Session::Identify()
    {
        if (!credential)
        {
            auto key = net::NetworkIdentity::Profile(owner.Namespace);
            if (!key)
                return false;
            credential = std::move(*key);
        }
        return credential->GetFingerprint() != net::Fingerprint{};
    }

    bool Session::Host(std::string_view address, std::uint16_t port, std::string_view name, const Hosting& options)
    {
        if (room.Mode != Role::Offline)
            return false;
        if (options.Mode == Access::LAN)
        {
            if (!options.Advertise.empty() || options.Port)
                return false;
            net::NetworkSecurity trusted;
            trusted.LANOnly = true;
            return Open(Role::Host, address, port, name, options.Dedicated, std::move(trusted));
        }
        if ((options.Mode != Access::Invite && options.Mode != Access::Public) || !Identify() || !ReadBans())
            return false;

        Invitation link;
        if (!options.Advertise.empty())
        {
            if (!link.Server.Parse(options.Advertise) || !link.Server.IsUnicast())
                return false;
        }
        else if (address != "0.0.0.0")
        {
            if (!link.Server.Parse(address) || !link.Server.IsUnicast())
                return false;
        }
        else
        {
            const auto routeAddress = net::LocalIPv4();
            if (!routeAddress || !link.Server.Parse(*routeAddress) || !link.Server.IsUnicast())
                return false;
        }
        link.Key = credential->GetFingerprint();
        if (options.Mode == Access::Invite)
        {
            link.Token = net::AccessToken::Generate();
            if (!link.Token)
                return false;
        }
        if (!Open(Role::Host, address, port, name, options.Dedicated, { .Local = credential, .ExpectedServer = {}, .Token = link.Token }))
            return false;
        link.Server.Port = options.Port ? options.Port : room.Port;
        invitation = link;
        return true;
    }

    bool Session::Join(const Invitation& link, std::string_view name)
    {
        if (room.Mode != Role::Offline || !link.Server.IsUnicast() || !link.Server.Port || link.Key == net::Fingerprint{} || !Identify())
            return false;
        return Open(Role::Guest, link.Server.Text(), link.Server.Port, name, false, { .Local = credential, .ExpectedServer = link.Key, .Token = link.Token });
    }

    const std::optional<Invitation>& Session::GetInvitation() const noexcept
    {
        return invitation;
    }

    Access Session::GetAccess() const noexcept
    {
        return access;
    }
}
