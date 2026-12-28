#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <format>
#include <utility>

namespace multiplayer::session
{
    using namespace protocol;

    Session::Session(net::NetworkContextRegistry& contexts, const foundry::ModIdentity& self, std::filesystem::path banFile, std::optional<net::NetworkIdentity> local) :
        registry(contexts),
        owner(self),
        banPath(std::move(banFile)),
        credential(std::move(local))
    {
    }

    Session::~Session()
    {
        Stop();
    }

    void Session::SetInstallation(const Compatibility& packages)
    {
        Stop();
        installation = packages;
    }

    std::string_view Session::GetMismatch() const noexcept
    {
        return mismatch;
    }

    bool Session::Start(Role mode, std::string_view address, std::uint16_t port, std::string_view name)
    {
        net::NetworkSecurity trusted;
        trusted.LANOnly = true;
        return Open(mode, address, port, name, false, std::move(trusted));
    }

    bool Session::StartDedicated(std::string_view address, std::uint16_t port, std::string_view name)
    {
        return Host(address, port, name, { .Dedicated = true });
    }

    bool Session::Open(Role mode, std::string_view address, std::uint16_t port, std::string_view name, bool dedicated, net::NetworkSecurity security)
    {
        if (room.Mode != Role::Offline || (mode != Role::Host && mode != Role::Guest && mode != Role::Discover) ||
            installation.Image.size() != 40 || installation.Mods.empty() || name.empty() || name.size() >= nickname.size() || name.find('\0') != name.npos)
            return false;
        platform::Endpoint target;
        if (!target.Parse(address) || (mode != Role::Host && !port) || (mode == Role::Guest && !target.IsUnicast()))
            return false;

        server = { target.Text(), port };
        if (mode == Role::Discover && server.Address != "255.255.255.255" && !net::IsLANAddress(server.Address))
            return false;
        if (!net::RandomBytes({ reinterpret_cast<std::uint8_t*>(&incarnation), sizeof(incarnation) }))
            return false;
        incarnation |= 1;
        access = Access::LAN;
        if (security.Local)
            access = security.Token ? Access::Invite : Access::Public;
        nickname.fill(0);
        std::ranges::transform(name, nickname.begin(), [](unsigned char c)
        {
            return c < 32 || c >= 127 ? ' ' : static_cast<char>(c);
        });
        room.Mode = mode;
        room.Dedicated = dedicated;
        nextParticipant = incarnation;
        Reset();
        if (mode == Role::Discover)
        {
            browser = std::make_unique<net::ServerBrowser>(owner.Identify("campaign"));
            return true;
        }

        net::NetworkOptions options;
        options.Capabilities = net::Transport::Both;
        options.DefaultTransport = net::Transport::TCP;
        options.Services = { foundry::Identifier("foundry:campaign") };
        options.MaxClients = pending.size();
        auto result = registry.Register(owner, "campaign", std::move(options), {}, std::move(security));
        if (result)
        {
            registration = std::move(*result);
            if (Subscribe())
            {
                if (mode == Role::Host && registration.Listen(server, net::Transport::Both, dedicated))
                {
                    room.Port = registration.GetContext().GetLocalServer()->GetEndpoint().Port;
                    UpdateContext();
                    return true;
                }
                if (mode == Role::Guest && registration.Connect(server, net::Transport::Both))
                    return true;
            }
        }
        Stop();
        return false;
    }

    void Session::Stop() noexcept
    {
        subscriptions.clear();
        browser.reset();
        registration.Reset();
        room = {};
        invitation.reset();
        access = Access::LAN;
        Reset();
        resume = {};
        history = {};
    }

    void Session::UpdateContext()
    {
        contextDirty = false;
        net::NetworkProperties data;
        data.Values[owner.Identify("dedicated")] = room.Dedicated;
        data.Values[owner.Identify("members")] = std::uint64_t(room.Members);
        data.Values[owner.Identify("local_slot")] = std::uint64_t(room.GetLocalPlayer());
        data.Values[owner.Identify("admitted")] = room.Mode == Role::Host || room.Local < Capacity;
        // Only assigned routes have a link. Pending transports and guests seen
        // through a server relay must never appear as direct packet senders.
        for (unsigned slot = 0; slot < peers.size(); ++slot)
            if (const auto& link = peers[slot].Link)
                data.Values[owner.Identify(std::format("connection_{}", slot))] = link->GetID();
        if (room.Mode == Role::Host && access == Access::LAN)
        {
            Listing listing;
            listing.Server = incarnation;
            listing.Image = installation.Image;
            listing.Title = nickname.data();
            listing.Full = room.Members == room.Playable();
            if (!registration.Advertise(&listing))
                contextDirty = true;
        }
        if (!registration.Update(std::move(data)))
            contextDirty = true;
    }

    void Session::ConnectionChanged(const net::ConnectionEvent& event)
    {
        const auto& link = event.Peer;
        if (event.IsConnected())
        {
            if (room.Mode == Role::Guest)
            {
                attempted = now;
                room.Error = JoinError::None;
                mismatch.clear();
                if (!link.Send(installation, net::Transport::TCP))
                    registration.Close();
                return;
            }
            if (access != Access::LAN)
            {
                const auto identity = link.GetIdentity();
                if (!identity)
                {
                    registration.Disconnect(link);
                    return;
                }
                if (std::ranges::find(bans, *identity, &BlockedPlayer::Key) != bans.end())
                {
                    Deny(link, JoinError::Banned);
                    return;
                }
            }
            if (link.GetTransports() == net::Transport::Both)
            {
                for (auto& candidate : pending)
                    if (!candidate.Peer)
                    {
                        candidate = { link, now + 5000, false };
                        return;
                    }
            }
            registration.Disconnect(link);
            return;
        }
        if (room.Mode == Role::Guest)
        {
            const auto error = event.Reason == net::Error::Authentication ? JoinError::Authentication : room.Error;
            auto reason = std::move(mismatch);
            const auto started = attempted;
            Reset();
            room.Error = error;
            mismatch = std::move(reason);
            attempted = started;
            retry = now + 500;
            return;
        }
        for (auto& candidate : pending)
            if (candidate.Peer && candidate.Peer->GetID() == link.GetID())
                candidate = {};
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
            if (peers[slot].Link && peers[slot].Link->GetID() == link.GetID())
            {
                Clear(slot);
                rosterPending = room.Guests();
                contextDirty = true;
                break;
            }
    }

    void Session::Check(const Compatibility& other, const net::Connection& peer)
    {
        if (room.Mode == Role::Guest)
        {
            if (room.Local != Unassigned || matched)
                return;
            room.Error = installation.Compare(other, mismatch);
            matched = room.Error == JoinError::None;
            if (matched)
            {
                Enter request;
                request.Resume = resume;
                if (!peer.Send(request, net::Transport::TCP))
                    registration.Close();
            }
            return;
        }
        const auto found = std::ranges::find_if(pending, [&](const Candidate& entry)
        {
            return entry.Peer && entry.Peer->GetID() == peer.GetID();
        });
        if (found == pending.end() || found->Answered)
            return;
        found->Answered = true;
        std::string detail;
        found->Compatible = peer.Send(installation, net::Transport::TCP).has_value() && installation.Compare(other, detail) == JoinError::None;
    }

    Member Session::Enroll(const ResumeKey& key, std::uint32_t occupant, const std::optional<net::Fingerprint>& identity)
    {
        std::size_t oldest = history.size();
        for (std::size_t i = 0; i < history.size(); ++i)
        {
            auto& entry = history[i];
            // In protected rooms the verified key is authoritative even when
            // a fresh process has forgotten its ticket or claims another one.
            if (entry.ID && (identity ? entry.Identity == identity : entry.Key == key))
            {
                if (entry.Present)
                    return {};
                entry.Present = true;
                return { entry.ID, i };
            }
            if (entry.Present)
                continue;
            if (oldest == history.size() || (history[oldest].ID && (!entry.ID || entry.Last < history[oldest].Last)))
                oldest = i;
        }
        if (oldest == history.size())
            return {};
        ResumeKey fresh;
        do
        {
            if (!net::RandomBytes({ reinterpret_cast<std::uint8_t*>(fresh.data()), sizeof(fresh) }))
                return {};
        }
        while (fresh == ResumeKey{} || std::ranges::any_of(history, [&](const Resident& entry)
        {
            return entry.Key == fresh;
        }));
        history[oldest] = { fresh, occupant, now, true, identity };
        return { occupant, oldest };
    }

    void Session::Admit(const Enter& request, const net::Connection& peer)
    {
        if (room.Mode != Role::Host)
            return;
        const auto found = std::ranges::find_if(pending, [&](const Candidate& entry)
        {
            return entry.Peer && entry.Peer->GetID() == peer.GetID();
        });
        if (found == pending.end() || !found->Compatible)
            return;
        found->Compatible = false;
        Assignment assignment;
        assignment.Server = incarnation;
        assignment.Dedicated = room.Dedicated;
        for (std::uint8_t slot = 1; slot < room.RouteLimit(); ++slot)
        {
            if (peers[slot].ID)
                continue;
            assignment.Slot = slot;
            do
                ++nextParticipant;
            while (!nextParticipant || nextParticipant == incarnation);
            const auto record = Enroll(request.Resume, nextParticipant, peer.GetIdentity());
            if (!record.ID)
            {
                Deny(peer, JoinError::Duplicate);
                return;
            }
            assignment.Participant = nextParticipant;
            assignment.Resume = history[record.Index].Key;
            if (!peer.Send(assignment, net::Transport::TCP))
            {
                history[record.Index].Present = false;
                return;
            }
            *found = {};
            peers[slot].Record = record;
            peers[slot].ID = assignment.Participant;
            peers[slot].Link = peer;
            peers[slot].Heard = now;
            peers[slot].Notify = room.Dedicated;
            room.Members |= 1 << slot;
            rosterPending = room.Guests();
            for (auto& value : values)
                value.Pending |= 1 << slot;
            contextDirty = true;
            return;
        }
        if (!peer.Send(assignment, net::Transport::TCP))
            registration.Disconnect(peer);
    }

    void Session::Assign(const Assignment& assignment, const net::Connection& peer)
    {
        if (room.Mode != Role::Guest || !matched || room.Local != Unassigned)
            return;
        if (assignment.Slot == Unassigned)
        {
            room.Error = JoinError::Full;
            return;
        }
        resume = assignment.Resume;
        room.Dedicated = assignment.Dedicated;
        room.Local = assignment.Slot;
        room.Members = (room.Dedicated ? 0 : 1) | (1 << room.Local);
        room.Error = JoinError::None;
        peers[0].ID = assignment.Server;
        peers[0].Link = peer;
        peers[0].Heard = now;
        peers[room.Local].ID = incarnation = assignment.Participant;
        attempted = nextSend = 0;
        contextDirty = true;
    }

    void Session::UpdateAdmission()
    {
        if (browser)
        {
            if (now >= nextControl)
            {
                const bool sent = browser->Query(server).has_value();
                if (server.Address == "255.255.255.255")
                    (void)browser->Query({ "127.0.0.1", server.Port });
                nextControl = now + (sent ? 500 : 1000);
            }
            Listing entry;
            net::Endpoint source;
            for (unsigned i = 0; i < offers.size() && browser->Receive(source, entry); ++i)
                if (source.Port == server.Port && net::IsLANAddress(source.Address))
                    RecordOffer(source, entry);
            return;
        }
        if (room.Mode == Role::Host)
        {
            for (auto& candidate : pending)
                if (candidate.Peer && now >= candidate.Deadline)
                {
                    const auto link = *candidate.Peer;
                    candidate = {};
                    registration.Disconnect(link);
                }
            for (std::uint8_t i = 1; i < Capacity; ++i)
                if (peers[i].Link && (traffic[i].NeedsResync || now - peers[i].Heard > 15000))
                {
                    const auto link = *peers[i].Link;
                    registration.Disconnect(link);
                }
        }
        else if (room.Local < Capacity)
        {
            if (now - peers[0].Heard > 15000)
                registration.Close();
        }
        else if (!room.IsDenied())
        {
            if (!attempted)
                attempted = now;
            const auto state = registration.GetContext().GetState();
            if (state == net::NetworkState::Closed && now >= retry)
            {
                retry = now + 500;
                if (!registration.Connect(server, net::Transport::Both))
                    room.Error = JoinError::Unanswered;
            }
            else if (state == net::NetworkState::Connected && (room.Error != JoinError::None || now - attempted >= 5000))
            {
                if (room.Error == JoinError::None)
                    room.Error = JoinError::Unanswered;
                registration.Close();
            }
            if (now - attempted >= 5000 && state != net::NetworkState::Connected)
                room.Error = JoinError::Unanswered;
        }
        if (contextDirty)
            UpdateContext();
    }
}
