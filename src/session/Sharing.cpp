#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::session
{
    using namespace protocol;

    Sharing::Sharing(Session& owner) noexcept :
        session(owner)
    {
    }

    std::uint32_t Sharing::Occupant(std::uint8_t slot) const noexcept
    {
        return slot < Capacity && (session.room.Members & (1u << slot)) ? session.peers[slot].ID : 0;
    }

    ScreenSignal Sharing::GetOffer(std::uint8_t slot) const noexcept
    {
        if (const auto id = Occupant(slot))
        {
            const auto& link = links[slot];
            if (link.ID == id && (slot == session.room.Local || session.now < link.Expires))
                return link.State;
        }
        return {};
    }

    void Sharing::Reset() noexcept
    {
        ++membership;
        source = Unassigned;
        released = 0;
        changed = requested = discontinuity = false;
        announce = refresh = first = queued = sent = head = count = 0;
        waiting = true;
        assembling = {};
        ready = {};
        pending = {};
    }

    void Sharing::Clear(std::uint8_t slot) noexcept
    {
        const auto previous = links[slot].State;
        if (source == slot)
            Leave();
        links[slot] = {};
        Release(previous);
    }

    void Sharing::Release(const Signal& previous) noexcept
    {
        if (!previous.Watching)
            return;
        const auto local = session.room.GetLocalPlayer();
        if (!previous.Accepts(Occupant(local), GetOffer(local).Stream, Signal::Audio | Signal::Video))
            return;
        // A leave and a new subscription can be processed in one socket poll.
        // Drop old predictive data and make capture observe the idle edge.
        const auto stopped = previous.Flags & (Signal::Audio | Signal::Video) & ~GetAudience();
        released |= stopped;
        if (stopped & Signal::Video)
        {
            first = queued = sent = 0;
            discontinuity = true;
            refresh = 0;
        }
    }

    std::uint8_t Sharing::TakeReleased() noexcept
    {
        return std::exchange(released, 0);
    }

    bool Sharing::Publish(platform::ShareQuality quality, bool audio) noexcept
    {
        const auto local = session.room.GetLocalPlayer();
        if (!Occupant(local) || !quality.IsValid() || GetOffer(local).Stream)
            return false;
        auto& link = links[local];
        link.ID = Occupant(local);
        auto& signal = link.State;
        if (!++generation)
            ++generation;
        signal.Stream = generation;
        released = 0;
        refresh = 0;
        discontinuity = false;
        signal.Quality = quality;
        if (audio)
            signal.Flags |= Signal::Sound;
        requested = changed = true;
        return true;
    }

    void Sharing::Withdraw() noexcept
    {
        const auto local = session.room.GetLocalPlayer();
        if (local < Capacity)
        {
            auto& signal = links[local].State;
            changed |= signal.Stream != 0;
            signal.Stream = 0;
            signal.Flags &= ~Signal::Sound;
        }
        pending = {};
        queued = first = sent = 0;
        requested = false;
    }

    bool Sharing::Watch(std::uint8_t slot, bool video, bool audio) noexcept
    {
        const auto local = session.room.GetLocalPlayer();
        const auto publisher = GetOffer(slot);
        audio = audio && (publisher.Flags & Signal::Sound);
        if (slot == local || !Occupant(local) || !publisher.Stream || (!audio && !video))
            return false;
        Leave();
        source = slot;
        auto& link = links[local];
        link.ID = Occupant(local);
        auto& signal = link.State;
        signal.Source = Occupant(slot);
        signal.Watching = publisher.Stream;
        if (video)
            signal.Flags |= Signal::Video | Signal::Refresh;
        if (audio)
            signal.Flags |= Signal::Audio;
        changed = true;
        return true;
    }

    void Sharing::Leave() noexcept
    {
        if (const auto local = session.room.GetLocalPlayer(); local < Capacity)
        {
            auto& signal = links[local].State;
            changed |= signal.Watching != 0;
            signal.Source = signal.Watching = 0;
            signal.Flags &= Signal::Sound;
        }
        if (source < Capacity)
            links[source].Sound.Discard();
        source = Unassigned;
        waiting = true;
        head = count = 0;
        assembling = {};
        ready = {};
    }

    std::uint8_t Sharing::GetSource() const noexcept
    {
        const auto signal = GetOffer(session.room.GetLocalPlayer());
        return signal.Accepts(Occupant(source), GetOffer(source).Stream, Signal::Audio | Signal::Video) ? source : Unassigned;
    }

    SeatMask Sharing::AudienceFor(std::uint8_t sender, std::uint8_t track) const noexcept
    {
        const auto offer = GetOffer(sender);
        if (!offer.Stream || (track == Signal::Audio && !(offer.Flags & Signal::Sound)))
            return 0;
        SeatMask targets = 0;
        const auto id = Occupant(sender);
        for (auto slot = session.room.FirstPlayer(); slot < Capacity; ++slot)
            if (slot != sender && GetOffer(slot).Accepts(id, offer.Stream, track))
                targets |= 1u << slot;
        return targets;
    }

    std::uint8_t Sharing::GetAudience() const noexcept
    {
        const auto local = session.room.GetLocalPlayer();
        return (AudienceFor(local, Signal::Audio) ? Signal::Audio : 0) | (AudienceFor(local, Signal::Video) ? Signal::Video : 0);
    }

    bool Sharing::TakeRefresh() noexcept
    {
        if (!requested || session.now < refresh || !(GetAudience() & Signal::Video))
            return false;
        refresh = session.now + 300;
        requested = false;
        return true;
    }

    void Sharing::Refresh() noexcept
    {
        if (GetSource() == Unassigned)
            return;
        auto& signal = links[session.room.Local].State;
        if (signal.Flags & Signal::Video)
        {
            waiting = true;
            count = head = 0;
            assembling.Bytes.clear();
            changed |= !(signal.Flags & Signal::Refresh);
            signal.Flags |= Signal::Refresh;
        }
    }

    void Sharing::Adopt(std::uint8_t sender, const Signal& state) noexcept
    {
        auto& link = links[sender];
        const auto id = Occupant(sender);
        if (link.ID != id)
            Clear(sender);
        if (link.State.Stream != state.Stream)
        {
            if (sender == source)
                Leave();
            link.Serial = link.Next = link.Total = 0;
            link.Sound = {};
        }
        const auto local = session.room.GetLocalPlayer();
        const auto own = GetOffer(local);
        const auto self = Occupant(local);
        if (state.Accepts(self, own.Stream, Signal::Video) &&
            (!GetOffer(sender).Accepts(self, own.Stream, Signal::Video) || (state.Flags & Signal::Refresh)))
            requested = true;
        const auto previous = link.State;
        link.State = state;
        link.ID = id;
        link.Expires = session.now + 2500;
        Release(previous);
    }

    bool Sharing::Send(std::uint8_t sender, SeatMask targets, Kind type, std::uint32_t number, Bytes body)
    {
        bool accepted = true;
        const auto forward = [&]<Kind Type>()
        {
            Frame<Type> packet;
            packet.Payload = body;
            for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            {
                if (!(targets & (1u << slot)) || slot == sender || slot == session.room.Local)
                    continue;
                const auto& recipient = session.peers[slot];
                if (!recipient.Link || !recipient.ID)
                    continue;
                packet.Routing = { Type, static_cast<std::uint8_t>((slot << 4) | sender), Occupant(sender), recipient.ID, number };
                if (!recipient.Link->Send(packet, PathFor(Type)))
                    accepted = false;
            }
        };
        if (type == Kind::Share)
            forward.template operator()<Kind::Share>();
        else
            forward.template operator()<Kind::Playback>();
        return accepted;
    }

    void Sharing::Receive(const Header& header, Bytes body)
    {
        const std::uint8_t sender = header.Route & 15;
        if (Occupant(sender) != header.Session)
            return;
        auto& link = links[sender];
        if (header.Type == Kind::Share)
        {
            const auto signal = Signal::Decode(body);
            if (!signal || signal->Source == header.Session || link.Commands > session.now + 600 ||
                (signal->Stream && signal->Stream == link.State.Stream && link.State.Quality != signal->Quality))
                return;
            Adopt(sender, *signal);
            link.Commands = std::max(link.Commands, session.now) + 75;
            if (session.room.Mode == Role::Host)
                Send(sender, session.room.Guests(), Kind::Share, 0, body);
            return;
        }
        const auto targets = AudienceFor(sender, Signal::Audio);
        if (!targets || protocol::Read<std::uint32_t>(body, 0) != link.State.Stream)
            return;
        if (link.Sound.Accept(header.Sequence, body.subspan(4), session.now, targets & (1u << session.room.Local)) && session.room.Mode == Role::Host)
            Send(sender, targets, Kind::Playback, header.Sequence, body);
    }

    void Sharing::Update()
    {
        if (source < Capacity && GetSource() == Unassigned)
            Leave();
        const auto local = session.room.GetLocalPlayer();
        if (!Occupant(local))
            return;
        const auto signal = GetOffer(local);
        if (changed || ((signal.Stream || signal.Watching) && session.now >= announce))
        {
            std::array<std::uint8_t, Signal::Size> bytes = {};
            signal.Encode(bytes);
            changed = !Send(local, session.room.Mode == Role::Host ? session.room.Guests() : 1, Kind::Share, 0, bytes);
            announce = session.now + 500;
        }
        if (queued)
            Flush();
    }

    void Sharing::Play(const Voice& voice)
    {
        const auto local = session.room.GetLocalPlayer();
        const auto targets = AudienceFor(local, Signal::Audio);
        if (!targets || voice.Size <= 1 || !Voice::Valid(voice.Payload()))
            return;
        std::array<std::uint8_t, 4 + Voice::Limit> bytes;
        Write(bytes, 0, GetOffer(local).Stream);
        std::ranges::copy(voice.Payload(), bytes.begin() + 4);
        Send(local, session.room.Mode == Role::Host ? targets : 1, Kind::Playback, voice.Serial, Bytes(bytes).first(4 + voice.Size));
    }

    std::optional<Voice> Sharing::Listen() noexcept
    {
        return GetSource() < Capacity ? links[source].Sound.Take() : std::optional<Voice>{};
    }
}
