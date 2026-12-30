#include <multiplayer/Rules.hpp>
#include <multiplayer/protocol/AreaSequence.hpp>
#include <multiplayer/session/Session.hpp>

#include <algorithm>

namespace multiplayer::session
{
    using namespace protocol;

    std::span<const Offer> Session::GetOffers() const noexcept
    {
        return { offers.data(), offerCount };
    }

    void Session::RecordOffer(const net::Endpoint& from, const Listing& listing)
    {
        if (from.Address.size() > 15)
            return;
        Offer entry = {};
        const auto id = listing.Server;
        std::ranges::copy(from.Address, entry.Address.begin());
        entry.Port = from.Port;
        entry.Full = listing.Full;
        entry.Different = listing.Image != installation.Image;
        std::ranges::transform(listing.Title, entry.Name.begin(), [](char c)
        {
            return c < 32 ? ' ' : c;
        });
        for (std::size_t i = 0; i < offerCount; ++i)
            if (sources[i].ID == id || offers[i].Address == entry.Address)
            {
                // A wildcard host also answers loopback. Keep the first working
                // address stable unless it misses two discovery rounds.
                if (offers[i].Address != entry.Address && now - sources[i].Seen <= 1000)
                    return;
                sources[i] = { id, now };
                offers[i] = entry;
                return;
            }
        if (offerCount < offers.size())
        {
            sources[offerCount] = { id, now };
            offers[offerCount++] = entry;
        }
    }

    void Session::Clear(std::uint8_t index) noexcept
    {
        const auto record = peers[index].Record;
        if (record.ID && history[record.Index].ID == record.ID)
        {
            history[record.Index].Present = false;
            history[record.Index].Last = now;
        }
        room.Members &= ~(1u << index);
        sharing.Clear(index);
        peers[index] = {};
        traffic[index].Reset();
    }

    void Session::Reset() noexcept
    {
        for (std::uint8_t i = 0; i < Capacity; ++i)
            Clear(i);
        sharing.Reset();
        chat = {};
        pending = {};
        feedback.reset();
        prediction = {};
        controls = {};
        attempt = feedbackSerial = 0;
        receivedFeedback = sentName = false;
        mismatch.clear();
        attempted = retry = 0;
        matched = false;
        contextDirty = true;
        if (room.Mode != Role::Host)
            room.Dedicated = false;
        offerCount = 0;
        room.Local = Unassigned;
        room.Error = JoinError::None;
        room.Control = {};
        adminLoad = 0;
        if (room.Mode == Role::Host)
        {
            room.Local = 0;
            room.Members = room.Dedicated ? 0 : 1;
            peers[0].ID = incarnation;
        }
        rosterPending = 0;
        values = {};
        nextControl = nextSend = rosterSerial = 0;
    }

    Room Session::GetRoom() const noexcept
    {
        return room;
    }

    std::uint64_t Session::GetSampleAge(std::uint8_t slot) const noexcept
    {
        return slot < Capacity && peers[slot].Sample ? now - peers[slot].Sampled : UINT64_MAX;
    }

    std::uint32_t Session::GetParticipant(std::uint8_t slot) const noexcept
    {
        return slot < Capacity ? peers[slot].ID : 0;
    }

    Member Session::GetMember(std::uint8_t slot) const noexcept
    {
        return room.Mode == Role::Host && slot < Capacity ? peers[slot].Record : Member{};
    }

    const Player* Session::GetSample(std::uint8_t slot) const noexcept
    {
        if (slot >= Capacity || !peers[slot].Sample || (room.Mode != Role::Host && now - peers[slot].Sampled > Stale))
            return nullptr;
        return &peers[slot].Pose;
    }

    const Path* Session::GetPath(std::uint8_t slot) const noexcept
    {
        return slot != room.Local && GetPlayer(slot) ? &peers[slot].Steps : nullptr;
    }

    Session::Value* Session::Find(std::uint32_t channel) noexcept
    {
        if (!channel)
            return nullptr;
        if (channel == AreaSequence::Channel(0) || channel == AreaSequence::Channel(1))
            return &values[(channel & 1)];
        if (channel == FlowChannel)
            return &values[2];
        if (channel == GrenadeChannel)
            return &values[3];
        if (channel == LoadoutChannel)
            return &values[4];
        if (channel == PauseChannel)
            return &values[5];
        if (channel == ServerRules::Channel)
            return &values[6];
        return nullptr;
    }

    bool Session::Publish(std::uint32_t channel, Bytes data) noexcept
    {
        if (!channel || room.Mode != Role::Host || data.size() > MaxValue)
            return false;
        auto* value = Find(channel);
        if (!value)
            return false;
        if (value->Size == data.size() && std::equal(data.begin(), data.end(), value->Data.begin()))
            return true;
        value->ID = channel;
        value->Size = data.size();
        std::copy(data.begin(), data.end(), value->Data.begin());
        value->Pending = room.Guests();
        return true;
    }

    Bytes Session::GetValue(std::uint32_t channel) const noexcept
    {
        for (const auto& value : values)
            if (value.ID == channel && (room.Mode == Role::Host || now - peers[0].Heard <= Stale))
                return Bytes(value.Data).first(value.Size);
        return {};
    }

    bool Session::Send(std::uint8_t slot, Stream stream, Bytes data)
    {
        if (slot >= Capacity || slot == room.Local || !peers[slot].ID)
            return false;
        if (room.Mode == Role::Guest && (slot || stream != Stream::Arms))
            return false;
        if (stream == Stream::Mission || stream == Stream::NPC)
        {
            if (room.Mode != Role::Host || !peers[slot].Pose.Ready || !peers[0].Pose.Ready || peers[slot].Pose.Level != peers[0].Pose.Level)
                return false;
            if (stream == Stream::Mission && !++transfer)
                ++transfer;
        }
        return traffic[slot].Send(stream, data, transfer, now);
    }

    std::size_t Session::Receive(std::uint8_t slot, Stream stream, Output output) noexcept
    {
        if (slot >= Capacity || slot == room.Local || !peers[slot].ID || ((stream == Stream::Mission || stream == Stream::NPC) && slot != 0))
            return 0;
        return traffic[slot].Receive(stream, output, now);
    }

    void Session::Control(const Header& header, Bytes body)
    {
        if (header.Type == Kind::Roster)
        {
            if ((rosterSerial && !IsNewer(header.Sequence, rosterSerial)) || room.Local >= room.RouteLimit() ||
                Read<std::uint32_t>(body, room.Local * 4) != incarnation || Read<std::uint32_t>(body, 0) != peers[0].ID)
                return;
            // The server identity is always present. Dedicated status determines whether it plays.
            const auto ids = Read<std::array<std::uint32_t, Capacity>>(body, 0);
            for (std::uint8_t i = 1; i < Capacity; ++i)
                if (ids[i] && (i >= room.RouteLimit() || std::find(ids.begin(), ids.begin() + i, ids[i]) != ids.begin() + i))
                    return;
            rosterSerial = header.Sequence;
            for (std::uint8_t i = 1; i < room.RouteLimit(); ++i)
            {
                const auto id = ids[i];
                if (id == peers[i].ID)
                    continue;
                contextDirty = true;
                Clear(i);
                if (id)
                {
                    room.Members |= 1 << i;
                    peers[i].ID = id;
                    peers[i].Heard = now;
                }
            }
            return;
        }
        const auto channel = Read<std::uint32_t>(body, 0);
        if (Read<std::uint32_t>(body, 4) != incarnation)
            return;
        auto* value = Find(channel);
        if (!value || (value->ID && !IsNewer(header.Sequence, value->Serial)))
            return;
        value->ID = channel;
        value->Serial = header.Sequence;
        value->Size = body.size() - 8;
        std::copy(body.begin() + 8, body.end(), value->Data.begin());
    }
}
