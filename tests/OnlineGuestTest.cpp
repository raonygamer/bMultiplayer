#include "OnlineFixtures.hpp"

#include <multiplayer/session/compat/Guest.hpp>

#include <runner/tests/Suite.hpp>

namespace
{
    using namespace multiplayer::session::compat;
    using namespace online;
    using runner::tests::Suite;

    /// Simulated provider connection. Packet tests supply the sender separately from the data.
    struct Service
    {
        Guest Client;                                       ///< Local adapter under test.
        Encoder Host;                                       ///< Owner-side framing only.
        Decoder Sink;                                       ///< Receives guest replies.
        std::array<Attribute, Fields.size()> Data = Fields; ///< Mutable provider attributes.
        Lobby Joined = Advert;                              ///< Fresh member snapshot.
        std::uint64_t Token = 0;                            ///< Captured callback generation.
        std::uint32_t Serial = 0;                           ///< Owner-side datagram ID.

        /// @param now Start time, milliseconds.
        void Begin(std::uint64_t now = 0)
        {
            const auto room = Listing::Find(Advert);
            RUNNER_CHECK(room);
            Joined.Attributes = Data;
            Joined.Free = 2;
            Token = Client.Begin(*room, 83, Local, now);
            RUNNER_CHECK(Token);
        }

        /// @param port Incoming channel.
        /// @return Provider route for the current owner.
        Route Source(Channel port = Channel::Game) const
        {
            return { Token, Owner, "BLCK7BE592AB", port };
        }

        /// @param now Local time of delivery.
        /// @param data Unframed announcement or update.
        /// @return Whether the guest accepted a complete message from the owner.
        bool Send(std::uint64_t now, Bytes data)
        {
            bool accepted = false;
            for (const auto part : Host.Encode(data, ++Serial, true))
                accepted |= Client.Receive(Source(), part, now);
            return accepted;
        }

        /// @param now Local transmit time.
        /// @param flags Expected guest flags.
        void Expect(std::uint64_t now, std::uint32_t flags)
        {
            const auto batch = Client.Poll(now);
            const auto route = batch.Destination;
            RUNNER_CHECK(route.Port == Channel::Game && route.Generation == Token && route.Peer == Owner && route.Socket == Listing::Socket);
            Bytes packet;
            for (const auto data : batch.Messages)
                packet = Sink.Receive(data, now);
            auto expected = Announce();
            Put(expected, 524, flags);
            Put(expected, 2356, Local.Session);
            Put(expected, 2360, Local.Member);
            RUNNER_CHECK(std::ranges::equal(packet, expected));
        }
    };

    /// Drop a seat request and an acknowledgement, then deliver a stale owner selection.
    void Join()
    {
        Service test;
        test.Begin();
        auto& client = test.Client;
        RUNNER_CHECK(client.GetStage() == Stage::Joining && client.Poll(40).Messages.empty());
        RUNNER_CHECK(!test.Send(50, Announce()));
        RUNNER_CHECK(client.Confirm(test.Token, test.Joined, "local", 100));
        RUNNER_CHECK(client.GetStage() == Stage::Assigning);
        std::array<std::uint8_t, 12> slot = { 'B', 'L', 'C', 'K', '1', 'H', '2', 'W', 'X', '3', 'P', 0 };
        for (const auto now : { 100, 1100 })
        {
            const auto request = client.Poll(now);
            RUNNER_CHECK(request.Destination.Port == Channel::Seat && request.Destination.Peer == Owner);
            RUNNER_CHECK(request.Messages.size() == 1 && std::ranges::equal(request.Messages.front(), slot));
            RUNNER_CHECK(client.Poll(now + 999).Messages.empty());
        }
        const auto source = test.Source(Channel::Seat);
        slot.back() = 3;
        RUNNER_CHECK(client.Receive(source, slot, 2100));
        RUNNER_CHECK(!client.Receive(source, slot, 2101));
        RUNNER_CHECK(client.GetStage() == Stage::Greeting && client.GetSeat() == 3);
        test.Expect(2101, 0x20000001);
        RUNNER_CHECK(test.Send(2150, Announce(0x07)));
        RUNNER_CHECK(client.GetStage() == Stage::Waiting);
        test.Expect(2150, 0x20000007);
        RUNNER_CHECK(test.Send(2170, Announce()));
        RUNNER_CHECK(client.GetStage() == Stage::Ready && client.GetTitle().Page == 3);
        test.Expect(2170, 0x20000017);
        RUNNER_CHECK(client.Poll(2519).Messages.empty());
        test.Expect(2520, 0x20000017);
        RUNNER_CHECK(test.Send(2540, Announce(0x37, 8)));
        RUNNER_CHECK(client.GetStage() == Stage::Starting && client.GetTitle().Page == 8);
        test.Expect(2540, 0x20000857);
        RUNNER_CHECK(!test.Send(2610, Announce(0x37, 6)));
        RUNNER_CHECK(!test.Send(2620, Announce()));
        test.Expect(2890, 0x20000857);
        RUNNER_CHECK(client.GetStage() == Stage::Starting && client.GetTitle().Page == 8);
        client.Leave(test.Token);
        RUNNER_CHECK(client.GetStage() == Stage::Idle && !client.GetSeat() && !client.GetTitle().Page);
    }

    /// Reject wrong identities, stale rooms and false seat assignments on either channel.
    void IdentityChecks()
    {
        Service test;
        test.Begin();
        auto& client = test.Client;
        test.Data[10].Value = "another";
        RUNNER_CHECK(client.Confirm(test.Token, test.Joined, "local", 0));
        auto route = test.Source(Channel::Seat);
        std::array<std::uint8_t, 12> slot = { 'B', 'L', 'C', 'K', '1', 'H', '2', 'W', 'X', '3', 'P', 4 };
        for (const auto& invalid : { Route{ test.Token + 1, Owner, Listing::Socket, Channel::Seat },
                                     Route{ test.Token, 42, Listing::Socket, Channel::Seat },
                                     Route{ test.Token, Owner, "BLCK7BE592AC", Channel::Seat }, test.Source() })
            RUNNER_CHECK(!client.Receive(invalid, slot, 0));
        for (std::size_t size = 0; size < slot.size(); ++size)
            RUNNER_CHECK(!client.Receive(route, Bytes(slot).first(size), 0));
        for (const auto number : { 0, 1, 2, 5, 255 })
        {
            slot.back() = static_cast<std::uint8_t>(number);
            RUNNER_CHECK(!client.Receive(route, slot, 0));
        }
        slot.back() = 4;
        ++slot[9];
        RUNNER_CHECK(!client.Receive(route, slot, 0) && !client.GetSeat());
        test.Data[12].Value = "local";
        RUNNER_CHECK(client.Confirm(test.Token, test.Joined, "local", 1) && client.GetSeat() == 4);
        test.Data[11].Value = "local";
        RUNNER_CHECK(!client.Confirm(test.Token, test.Joined, "local", 2));
        RUNNER_CHECK(client.GetFailure() == Failure::SeatChanged && !client.GetSeat());
    }

    /// Owner migration and reconnect must never graft old fragments onto a new route.
    void Reconnect()
    {
        Service test;
        test.Begin();
        auto& client = test.Client;
        test.Data[11].Value = "local";
        RUNNER_CHECK(client.Confirm(test.Token, test.Joined, "local", 0));
        const auto old = test.Source();
        auto data = Announce();
        std::fill(data.begin() + 12, data.begin() + 524, 255);
        std::fill(data.begin() + 528, data.begin() + 2348, 255);
        const auto parts = test.Host.Encode(data, 5, false);
        RUNNER_CHECK(parts.size() == 3 && !client.Receive(old, parts.front(), 10));
        ++test.Joined.Owner;
        RUNNER_CHECK(!client.Confirm(test.Token, test.Joined, "local", 20));
        RUNNER_CHECK(client.GetFailure() == Failure::OwnerChanged && client.Poll(21).Messages.empty());
        test.Joined.Owner = Owner;
        test.Begin(22);
        RUNNER_CHECK(client.Confirm(test.Token, test.Joined, "local", 22));
        RUNNER_CHECK(!client.Confirm(old.Generation, test.Joined, "local", 22));
        client.Leave(old.Generation);
        for (const auto part : parts.subspan(1))
            RUNNER_CHECK(!client.Receive(test.Source(), part, 25));
        RUNNER_CHECK(!client.Receive(old, parts.front(), 30));
        RUNNER_CHECK(client.Receive(test.Source(), parts.front(), 30));
        RUNNER_CHECK(client.GetStage() == Stage::Ready);
        test.Expect(30, 0x20000017);
        test.Expect(3030, 0x20000001);
        RUNNER_CHECK(client.GetStage() == Stage::Greeting);
        auto wrong = Announce();
        Put(wrong, 2348, 0xAABBCCDD);
        RUNNER_CHECK(!test.Send(15000, wrong));
        RUNNER_CHECK(client.Poll(15030).Messages.empty() && client.GetFailure() == Failure::Timeout);
    }

    const Suite Exchange(BRUNNER_TEST_NAME, "join", Join);         ///< Provider through launch.
    const Suite Sender(BRUNNER_TEST_NAME, "seat", IdentityChecks); ///< Authority and channels.
    const Suite Epoch(BRUNNER_TEST_NAME, "reconnect", Reconnect);  ///< Recycled provider route.
}
