#include <multiplayer/protocol/AreaSequence.hpp>
#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <charconv>
#include <random>

namespace multiplayer::session
{
    using namespace protocol;
    using platform::Endpoint;

    namespace
    {
        /// @param text Dotted decimal IPv4 address.
        /// @param target Destination bytes.
        /// @return Whether exactly four octets were given.
        bool Parse(std::string_view text, Endpoint& target)
        {
            if (text.empty())
                return false;
            const char* begin = text.data();
            const char* end = begin + text.size();
            for (unsigned i = 0; i < 4; ++i)
            {
                auto [next, error] = std::from_chars(begin, end, target.Address[i]);
                if (error != std::errc())
                    return false;
                if (i == 3)
                    return next == end;
                if (next == end || *next != '.')
                    return false;
                begin = next + 1;
            }
            return false;
        }
    }

    Session::Session(std::string_view image) :
        identity(image)
    {
    }

    Session::~Session()
    {
        Stop();
    }

    bool Session::Start(Role mode, std::string_view address, std::uint16_t port, std::string_view name)
    {
        if (room.Mode != Role::Offline || (mode != Role::Host && mode != Role::Guest && mode != Role::Discover) || identity.size() != 40 ||
            name.empty() || name.size() >= nickname.size() || name.find('\0') != name.npos)
            return false;
        Endpoint target = {};
        if (!Parse(address, target) || (mode == Role::Discover && !port) || (mode == Role::Guest && (!port || !target.Address[0] || target.Address[0] >= 224)))
            return false;
        target.Port = port;
        Endpoint local = mode == Role::Host ? target : Endpoint{};
        incarnation = std::random_device{}() | 1u;
        if (!socket.Open(local, mode == Role::Discover))
            return false;
        server = target;
        nickname.fill(0);
        std::copy(name.begin(), name.end(), nickname.begin());
        room.Mode = mode;
        room.Port = local.Port;
        Reset();
        return true;
    }

    std::span<const Offer> Session::GetOffers() const noexcept
    {
        return { offers.data(), offerCount };
    }

    void Session::RecordOffer(Endpoint from, std::uint32_t id, Bytes body) noexcept
    {
        if (from.Port != server.Port || body[104] > 1)
            return;
        Offer entry = {};
        auto* cursor = entry.Address.data();
        for (unsigned i = 0; i < 4; ++i)
        {
            if (i)
                *cursor++ = '.';
            cursor = std::to_chars(cursor, entry.Address.data() + 15, from.Address[i]).ptr;
        }
        entry.Port = from.Port;
        entry.Full = body[104] != 0;
        entry.Different = std::memcmp(body.data(), identity.data(), 40) != 0;
        for (unsigned i = 0; i < 63 && body[40 + i]; ++i)
            entry.Name[i] = body[40 + i] >= 32 ? static_cast<char>(body[40 + i]) : ' ';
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
        room.Members &= ~(1u << index);
        peers[index] = {};
        traffic[index].Reset();
    }

    void Session::Reset() noexcept
    {
        for (std::uint8_t i = 0; i < Capacity; ++i)
            Clear(i);
        if (room.Mode == Role::Guest && room.Local != Unassigned)
        {
            // A one-way timeout may leave our old receipts alive at the host.
            incarnation += 2;
        }
        offerCount = 0;
        room.Local = Unassigned;
        room.Error = JoinError::None;
        if (room.Mode == Role::Host)
        {
            room.Local = 0;
            room.Members = 1;
            peers[0].ID = incarnation;
        }
        values = {};
        nextControl = nextSend = rosterSerial = 0;
    }

    void Session::Stop() noexcept
    {
        if (room.Mode == Role::Offline)
            return;
        if (room.Local < Capacity)
        {
            for (std::uint8_t i = 0; i < Capacity; ++i)
                if (i != room.Local && peers[i].ID && (!i || room.Mode == Role::Host))
                    Transmit(i, Kind::Bye, 0);
        }
        socket.Close();
        room = {};
        Reset();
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

    const Player* Session::GetPlayer(std::uint8_t slot) const noexcept
    {
        if (slot >= Capacity || !peers[slot].Sample || now - peers[slot].Sampled > Stale)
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
            return &values[ModChannels + (channel & 1)];
        if (channel == FlowChannel)
            return &values[ModChannels + 2];
        if (channel == CrossingChannel)
            return &values[ModChannels + 3];
        if (channel == GrenadeChannel)
            return &values[ModChannels + 4];
        Value* empty = nullptr;
        for (auto& value : std::span(values).first(ModChannels))
        {
            if (value.ID == channel)
                return &value;
            if (!empty && !value.ID)
                empty = &value;
        }
        return empty;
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
        nextControl = 0;
        return true;
    }

    Bytes Session::GetValue(std::uint32_t channel) const noexcept
    {
        for (const auto& value : values)
            if (value.ID == channel && (room.Mode == Role::Host || now - value.Updated <= Stale))
                return Bytes(value.Data).first(value.Size);
        return {};
    }

    bool Session::Send(std::uint8_t slot, Stream stream, Bytes data)
    {
        if (slot >= Capacity || slot == room.Local || !peers[slot].ID)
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

    void Session::Transmit(std::uint8_t index, Kind type, std::size_t size, Endpoint endpoint) noexcept
    {
        const auto route = static_cast<std::uint8_t>((index << 4) | room.Local);
        const Header header = { Magic, Version, type, route, incarnation, ++sequence, static_cast<std::uint32_t>(now) };
        Write(outgoing, 0, header);
        if (!endpoint.Port)
            endpoint = room.Mode == Role::Host ? peers[index].Address : server;
        socket.Send(endpoint, Bytes(outgoing).first(HeaderSize + size));
    }

    void Session::Control(const Header& header, Bytes body)
    {
        if (header.Type == Kind::Roster)
        {
            if ((rosterSerial && !IsNewer(header.Sequence, rosterSerial)) || !(body[32] & (1 << room.Local)) ||
                Read<std::uint32_t>(body, room.Local * 4) != incarnation || Read<std::uint32_t>(body, 0) != peers[0].ID)
                return;
            rosterSerial = header.Sequence;
            for (std::uint8_t i = 1; i < Capacity; ++i)
            {
                const auto id = body[32] & (1 << i) ? Read<std::uint32_t>(body, 4 * i) : 0;
                if (id == peers[i].ID)
                    continue;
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
        value->Updated = now;
        value->Size = body.size() - 8;
        std::copy(body.begin() + 8, body.end(), value->Data.begin());
    }
}
