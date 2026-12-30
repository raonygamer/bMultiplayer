#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <cstring>

namespace multiplayer::session
{
    using namespace protocol;

    bool Sharing::Submit(std::vector<std::byte>& bytes, bool key)
    {
        if (bytes.empty() || bytes.size() > Picture::Limit || !(GetAudience() & Signal::Video))
            return false;
        if (queued == pending.size())
        {
            // Finish an in-flight access unit. Discard dependent pictures as
            // a group, resuming from the next independent reference.
            queued = sent ? 1 : 0;
            discontinuity = true;
        }
        if (discontinuity && !key)
        {
            requested = true;
            return false;
        }
        discontinuity = false;
        auto& frame = pending[(first + queued++) % pending.size()];
        frame.Bytes.swap(bytes);
        frame.Key = key;
        return true;
    }

    bool Sharing::SendPicture(Picture& frame, SeatMask targets)
    {
        const std::uint8_t sender = frame.Route & 15;
        bool accepted = true;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            if (!(targets & (1u << slot)) || slot == sender || slot == session.room.Local)
                continue;
            const auto& recipient = session.peers[slot];
            if (!recipient.Link || !recipient.ID)
                continue;
            frame.Route = static_cast<std::uint8_t>((slot << 4) | sender);
            frame.Recipient = recipient.ID;
            if (!recipient.Link->Send(frame, net::Transport::TCP))
                accepted = false;
        }
        return accepted;
    }

    void Sharing::Flush()
    {
        const auto local = session.room.GetLocalPlayer();
        const auto targets = AudienceFor(local, Signal::Video);
        if (!targets)
        {
            first = queued = sent = 0;
            return;
        }

        // A 60 fps stream must catch up after a large keyframe even at
        // 30 Hz. Bound bytes as well as pictures, leaving 112 KiB of the
        // reliable queue for mission traffic and chat on a busy tick.
        Picture part;
        part.Stream = GetOffer(local).Stream;
        part.Sender = Occupant(local);
        std::size_t budget = 3 * Picture::Chunk;
        unsigned completed = 0;
        while (queued && completed < 4)
        {
            const auto& image = pending[first];
            const auto length = std::min(image.Bytes.size() - sent, Picture::Chunk);
            if (length > budget)
                break;
            budget -= length;
            if (!sent)
                ++serial;
            part.Route = local;
            part.Serial = serial;
            part.Total = static_cast<std::uint32_t>(image.Bytes.size());
            part.Offset = static_cast<std::uint32_t>(sent);
            part.Key = image.Key;
            const Bytes bytes(reinterpret_cast<const std::uint8_t*>(image.Bytes.data()), image.Bytes.size());
            part.Data = bytes.subspan(sent, length);
            if (!SendPicture(part, session.room.Mode == Role::Host ? targets : 1))
                requested = true;
            sent += part.Data.size();
            if (sent == image.Bytes.size())
            {
                first = (first + 1) % pending.size();
                --queued;
                ++completed;
                sent = 0;
            }
        }
    }

    void Sharing::Receive(const Picture& frame)
    {
        const std::uint8_t sender = frame.Route & 15;
        const auto offer = GetOffer(sender);
        if (!offer.Stream || frame.Stream != offer.Stream || frame.Sender != Occupant(sender))
            return;
        const auto targets = AudienceFor(sender, Signal::Video);
        if (!targets)
            return;
        auto& link = links[sender];
        const bool local = (targets & (1u << session.room.Local)) != 0;
        if (!frame.Offset)
        {
            if (link.Total && !IsNewer(frame.Serial, link.Serial))
                return;

            // Charge a whole picture once. Permit a keyframe burst, but no
            // unlimited series of large frames or tiny commands.
            // Deadlines stay in the same units across quality changes.
            // Accept a burst up to the largest frame and twice the nominal
            // bit rate, plus the pictures queued behind a maximum-sized keyframe.
            const auto bitrate = static_cast<std::uint64_t>(offer.Quality.GetBitrate());
            const auto period = 1'000'000u / static_cast<unsigned>(offer.Quality.Rate);
            const auto now = session.now * 1000;
            if (link.BytesDue > now + Picture::Limit * 4'000'000ull / bitrate || link.FramesDue > now + pending.size() * period)
                return;
            link.BytesDue = std::max(link.BytesDue, now) + frame.Total * 4'000'000ull / bitrate;
            link.FramesDue = std::max(link.FramesDue, now) + period;
            if (local && link.Total && (frame.Serial != link.Serial + 1 || link.Next != link.Total))
                Refresh();
            link.Serial = frame.Serial;
            link.Total = frame.Total;
            link.Key = frame.Key;
            link.Next = 0;
        }
        if (link.Serial != frame.Serial || link.Key != frame.Key || link.Total != frame.Total || link.Next != frame.Offset)
            return;
        link.Next += static_cast<std::uint32_t>(frame.Data.size());

        // Relays forward validated slices directly. A dedicated server never
        // buffers an access unit, opens a decoder or creates a capture device.
        if (session.room.Mode == Role::Host && (targets & ~1u))
        {
            Picture relay;
            relay.Route = sender;
            relay.Sender = frame.Sender;
            relay.Stream = frame.Stream;
            relay.Serial = frame.Serial;
            relay.Total = frame.Total;
            relay.Offset = frame.Offset;
            relay.Key = frame.Key;
            relay.Data = frame.Data;
            SendPicture(relay, targets);
        }
        if (!local || (waiting && !frame.Key))
            return;
        if (!frame.Offset)
            assembling.Bytes.clear();
        if (assembling.Bytes.size() != frame.Offset)
        {
            Refresh();
            return;
        }
        const auto part = std::as_bytes(frame.Data);
        assembling.Bytes.insert(assembling.Bytes.end(), part.begin(), part.end());
        if (link.Next != link.Total)
            return;
        if (count == ready.size())
        {
            if (!frame.Key)
            {
                Refresh();
                return;
            }
            count = head = 0;
        }
        auto& result = ready[(head + count++) % ready.size()];
        result.Bytes.swap(assembling.Bytes);
        result.Key = frame.Key;
        if (waiting)
        {
            links[session.room.Local].State.Flags &= ~Signal::Refresh;
            changed = true;
            waiting = false;
        }
    }

    bool Sharing::Read(std::vector<std::byte>& bytes, bool& key) noexcept
    {
        if (!count || GetSource() >= Capacity)
            return false;
        auto& picture = ready[head];
        bytes.swap(picture.Bytes);
        key = picture.Key;
        head = (head + 1) % ready.size();
        --count;
        return true;
    }
}
