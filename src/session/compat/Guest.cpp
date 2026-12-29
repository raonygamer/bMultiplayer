#include <multiplayer/session/compat/Guest.hpp>

#include <algorithm>

namespace multiplayer::session::compat
{
    using namespace protocol::compat;

    namespace
    {
        constexpr std::uint64_t Retry = 1000;    ///< Seat request interval, milliseconds.
        constexpr std::uint64_t Heartbeat = 350; ///< Title announcement interval, milliseconds.
        constexpr std::uint64_t Fresh = 3000;    ///< Silence after which readiness must be renegotiated.
        constexpr std::uint64_t Timeout = 15000; ///< Maximum silence during admission.
        constexpr std::uint64_t Loading = 90000; ///< Allow disc streaming during an accepted launch.

        /// Private member attributes can arrive before or after the seat reply.
        struct Roster
        {
            std::uint8_t Seat = 0;  ///< Local assignment, zero if not yet published.
            std::uint8_t Other = 0; ///< Bits occupied by other provider members.
        };

        /// @param lobby Confirmed membership with any private seat fields.
        /// @param member Local account identifier from the provider.
        /// @return One unambiguous roster, or no result on a contradictory assignment.
        std::optional<Roster> ReadRoster(const Lobby& lobby, std::string_view member) noexcept
        {
            if (member.empty() || member.size() > 128 || member == "-")
                return {};
            std::array<std::string_view, 3> assigned{};
            for (const auto& [key, value] : lobby.Attributes)
            {
                if (key.size() != 5 || !key.starts_with("seat") || key[4] < '2' || key[4] > '4')
                    continue;
                auto& id = assigned[key[4] - '2'];
                if (!id.empty() || value.empty() || value.size() > 128 ||
                    (value != "-" && std::ranges::find(assigned, value) != assigned.end()))
                    return {};
                id = value;
            }
            Roster result;
            for (std::uint8_t index = 0; index < assigned.size(); ++index)
            {
                const auto id = assigned[index];
                if (id.empty() || id == "-")
                    continue;
                if (index + 2u > lobby.Capacity)
                    return {};
                if (id == member)
                    result.Seat = index + 2;
                else
                    result.Other |= static_cast<std::uint8_t>(2u << index);
            }
            return result;
        }
    }

    std::uint64_t Guest::Begin(const Listing& selected, Peer local, Identity identity, std::uint64_t now) noexcept
    {
        if (stage != Stage::Idle || !identity.Valid() || !local || !selected.Owner || local == selected.Owner ||
            selected.Rules.Capacity < 2 || selected.Rules.Capacity > 4 || selected.Players >= selected.Rules.Capacity ||
            !selected.Players || selected.Room < 100000000 || selected.Room > 999999999 || Listing::Lookup(selected.Code()) != selected.ID)
            return 0;
        room = selected;
        guest = identity;
        stage = Stage::Joining;
        failure = Failure::None;
        last = now;
        if (!++generation)
            ++generation;
        return generation;
    }

    bool Guest::Confirm(std::uint64_t token, const Lobby& lobby, std::string_view member, std::uint64_t now) noexcept
    {
        if (token != generation || !Active(now))
            return false;
        if (!room.Matches(lobby) || lobby.Capacity - lobby.Free < 2)
        {
            Close(lobby.Owner != room.Owner ? Failure::OwnerChanged : Failure::RoomChanged);
            return false;
        }
        const auto roster = ReadRoster(lobby, member);
        if (!roster || (seat && ((roster->Seat && roster->Seat != seat) || (roster->Other & (1u << (seat - 1))))))
        {
            Close(Failure::SeatChanged);
            return false;
        }
        occupied = roster->Other;
        if (!seat && roster->Seat)
            Assign(roster->Seat, now);
        else if (stage == Stage::Joining)
        {
            stage = Stage::Assigning;
            pending = true;
            last = now;
        }
        return true;
    }

    void Guest::Assign(std::uint8_t number, std::uint64_t now) noexcept
    {
        seat = number;
        stage = Stage::Greeting;
        pending = true;
        last = now;
    }

    bool Guest::Receive(const Route& source, Bytes datagram, std::uint64_t now) noexcept
    {
        if (source.Generation != generation || source.Peer != room.Owner || source.Socket != Listing::Socket || !Active(now))
            return false;
        if (source.Port == Channel::Seat)
        {
            if (stage != Stage::Assigning || datagram.size() != room.ID.size() + 1 ||
                !std::ranges::equal(datagram.first(room.ID.size()), room.ID))
                return false;
            const auto number = datagram.back();
            if (number < 2 || number > room.Rules.Capacity || (occupied & (1u << (number - 1))))
                return false;
            Assign(number, now);
            return true;
        }
        if (source.Port != Channel::Game || !seat)
            return false;
        const auto data = decoder.Receive(datagram, now);
        const auto message = Title::Read(data, room);
        if (!message)
            return false;
        // The title has no packet counter. A late selection cannot override a
        // page already acknowledged, or turn it into a second launch.
        if (stage == Stage::Starting && (!message->Start || message->Page != title.Page))
            return false;
        title = *message;
        last = now;
        const auto next = title.Start ? Stage::Starting : title.Ready ? Stage::Ready
                                                                      : Stage::Waiting;
        pending |= next != stage;
        stage = next;
        return true;
    }

    Delivery Guest::Poll(std::uint64_t now) noexcept
    {
        if (!Active(now) || stage == Stage::Joining)
            return {};
        const bool assigning = stage == Stage::Assigning;
        if (!pending && (now < sent || now - sent < (assigning ? Retry : Heartbeat)))
            return {};
        pending = false;
        sent = now;
        Route route{ generation, room.Owner, Listing::Socket, Channel::Game };
        if (assigning)
        {
            route.Port = Channel::Seat;
            std::ranges::copy(room.ID, scratch.begin());
            scratch[room.ID.size()] = 0;
            request = Bytes(scratch).first(room.ID.size() + 1);
            return { route, { &request, 1 } };
        }
        const auto packet = title.Write(scratch, room.Room, guest, title.Ready, stage == Stage::Starting);
        return { route, encoder.Encode(packet, ++serial, title.Compact) };
    }

    bool Guest::Active(std::uint64_t now) noexcept
    {
        if (stage == Stage::Idle || now < last)
            return false;
        if (now - last >= (stage == Stage::Starting ? Loading : Timeout))
        {
            Close(Failure::Timeout);
            return false;
        }
        if ((stage == Stage::Ready || stage == Stage::Waiting) && now - last >= Fresh)
        {
            stage = Stage::Greeting;
            pending = true;
            title = {};
        }
        return true;
    }

    void Guest::Leave(std::uint64_t token) noexcept
    {
        if (token == generation && stage != Stage::Idle)
            Close(Failure::None);
    }

    void Guest::Close(Failure reason) noexcept
    {
        decoder.Reset();
        room = {};
        guest = {};
        title = {};
        seat = occupied = 0;
        pending = false;
        request = {};
        stage = Stage::Idle;
        failure = reason;
    }
}
