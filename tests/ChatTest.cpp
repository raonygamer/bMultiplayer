#include "network/Nodes.hpp"

#include <multiplayer/protocol/Chat.hpp>
#include <multiplayer/ui/ChatDraft.hpp>

#include <memory>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::protocol;
    using namespace multiplayer::testing;
    using runner::tests::Suite;
    using session::ChatLine;
    using session::ChatResult;

    /// @param service Local reader.
    /// @return Newest line, failing the current test before dereferencing a missing message.
    const ChatLine& Latest(const session::Session& service)
    {
        if (const auto* line = service.GetChat().Get(0))
            return *line;
        throw runner::tests::Failure{};
    }

    /// Moving, replacing and deleting must preserve the UTF-8 boundaries of the draft.
    void Editing()
    {
        ui::ChatDraft line;
        line.Move(false);
        line.Erase(true);
        RUNNER_CHECK(line.Insert(U'ç') && line.Insert(U'ã') && line.Insert(U'o'));
        RUNNER_CHECK(line.GetText() == "ção" && line.GetCursor() == 5);
        line.Move(false);
        line.Erase(false);
        RUNNER_CHECK(line.GetText() == "ço" && line.GetCursor() == 2);
        line.Place(false);
        line.Erase(true);
        RUNNER_CHECK(line.GetText() == "o" && !line.GetCursor());
        RUNNER_CHECK(line.Insert(U'ã'));
        line.Place(false);
        line.Move(true);
        RUNNER_CHECK(line.GetCursor() == 2);
        line.SelectAll();
        RUNNER_CHECK(!line.Insert(U'\n') && line.Selected() && line.GetText() == "ão");
        line.Move(false);
        RUNNER_CHECK(!line.GetCursor() && !line.Selected());
        line.SelectAll();
        RUNNER_CHECK(line.Insert(U'/') && line.GetText() == "/" && line.GetCursor() == 1);
        line.SelectAll();
        line.Erase(false);
        RUNNER_CHECK(!line.Selected() && !line.GetCursor() && line.GetText().empty());
    }

    /// Enforce both limits during editing, including a failed two-byte insertion with one byte left.
    void Bounds()
    {
        ui::ChatDraft line;
        for (std::size_t i = 0; i < Chat::Length; ++i)
            RUNNER_CHECK(line.Insert(U'g'));
        RUNNER_CHECK(!line.Insert(U'g') && Chat::Valid(line.GetText()));
        line.Clear();
        for (std::size_t i = 1; i < Chat::Limit / 2; ++i)
            RUNNER_CHECK(line.Insert(U'á'));
        line.Place(false);
        RUNNER_CHECK(line.Insert(U'q') && !line.Insert(U'á') && line.GetCursor() == 1);
        RUNNER_CHECK(line.Insert(U'z') && !line.Insert(U' '));
        RUNNER_CHECK(line.GetText().size() == Chat::Limit && Chat::Valid(line.GetText()));
        line.Erase(true);
        RUNNER_CHECK(line.Insert(U'á') && Chat::Valid(line.GetText()));
        line.SelectAll();
        RUNNER_CHECK(line.Insert(U'ç') && line.GetText() == "ç");
    }

    /// Accumulate credit by elapsed time, including after long pauses.
    void Budget()
    {
        session::ChatBudget limiter;
        for (unsigned i = 0; i < 4; ++i)
            RUNNER_CHECK(limiter.Spend(100));
        RUNNER_CHECK(!limiter.Spend(100) && !limiter.Spend(1099) && !limiter.Spend(20));
        RUNNER_CHECK(limiter.Spend(1100) && !limiter.Spend(1100));
        for (unsigned i = 0; i < 4; ++i)
            RUNNER_CHECK(limiter.Spend(UINT64_MAX));
        RUNNER_CHECK(!limiter.Spend(UINT64_MAX));
    }

    /// Only canonical, single-line chat text can reach the native font or log.
    void Format()
    {
        RUNNER_CHECK(Chat::Valid("Squad 1") && Chat::Valid("Posição segura!"));
        RUNNER_CHECK(Chat::Valid(std::string(Chat::Length, 'A')));
        RUNNER_CHECK(!Chat::Valid(std::string(Chat::Length + 1, 'A')));
        for (auto text : { "", " ", "  message", "message ", "A\nB", "X\t", "\x7F", "\xC3", "\xC2\xAD",
                           "\xC1\x81", "\xE0\x81\x81", "\xED\xA0\x80", "\xE2\x80\xAE", "\xFF" })
            RUNNER_CHECK(!Chat::Valid(text));
        RUNNER_CHECK(!Chat::Valid(std::string_view("A\0B", 3)));

        Buffer data{};
        Chat line{ {}, { 0, 42 }, "Hi" };
        const auto length = line.Encode(data);
        RUNNER_CHECK(length == 7 && PathFor(Kind::Say) == foundry::network::Transport::TCP);
        RUNNER_CHECK(Validate(Kind::Say, Bytes(data).first(length)));
        RUNNER_CHECK(!Validate(Kind::Chat, Bytes(data).first(length)));
        for (auto size = 0u; size <= Chat::AddressSize; ++size)
            RUNNER_CHECK(!Chat::Decode(Bytes(data).first(size), false));
        line.Author = { 1, 9 };
        RUNNER_CHECK(!line.Encode(Output(data).first(11)));
        const auto relay = line.Encode(data);
        RUNNER_CHECK(relay == 12 && Validate(Kind::Chat, Bytes(data).first(relay)));
        RUNNER_CHECK(PathFor(Kind::Chat) == foundry::network::Transport::TCP);
        data[0] = 0;
        RUNNER_CHECK(!Validate(Kind::Chat, Bytes(data).first(relay)));
        data[0] = Unassigned;
        RUNNER_CHECK(!Validate(Kind::Chat, Bytes(data).first(relay)));
        data[0] = 1;
        data[5] = 255;
        RUNNER_CHECK(!Validate(Kind::Chat, Bytes(data).first(relay)));
    }

    /// Deliver a new arrival's chat before the next periodic replication tick.
    void Early()
    {
        auto host = std::make_unique<Node>(Image);
        auto first = std::make_unique<Node>(Image);
        auto second = std::make_unique<Node>(Image);
        RUNNER_CHECK(host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
        const auto port = host->Campaign.GetRoom().Port;
        RUNNER_CHECK(first->Campaign.Start(Role::Guest, Loopback, port, "Bravo"));
        Exchange(*host, *first, 100);
        Exchange(*host, *first, 134);
        RUNNER_CHECK(second->Campaign.Start(Role::Guest, Loopback, port, "Charlie"));
        Exchange(*host, *second, 140);
        const auto& sender = second->Campaign.GetRoom();
        RUNNER_CHECK(sender.Local == 2);
        RUNNER_CHECK(second->Campaign.Submit("arrival", second->Campaign.GetAudience()) == ChatResult::Sent);
        Exchange(*host, *second, 141);
        Exchange(*host, *first, 142);
        RUNNER_CHECK(first->Campaign.GetChat().Get(0) && Latest(first->Campaign).Text == "arrival");
        RUNNER_CHECK(first->Campaign.GetParticipant(2) == host->Campaign.GetParticipant(2));
    }

    /// Two independently admitted guests. The first seat can leave and be reused.
    struct RoomTest
    {
        std::unique_ptr<Node> Host = std::make_unique<Node>(Image); ///< Ordinary listening server.
        std::unique_ptr<Node> One = std::make_unique<Node>(Image);  ///< First guest.
        std::unique_ptr<Node> Two = std::make_unique<Node>(Image);  ///< Second guest.
        std::uint64_t Time = 0;                                     ///< Shared virtual monotonic time.

        RoomTest()
        {
            RUNNER_CHECK(Host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
            const auto port = Host->Campaign.GetRoom().Port;
            RUNNER_CHECK(One->Campaign.Start(Role::Guest, Loopback, port, "Bravo"));
            Step();
            RUNNER_CHECK(Two->Campaign.Start(Role::Guest, Loopback, port, "Charlie"));
            Step();
            Step();
            RUNNER_CHECK(One->Campaign.GetRoom().Local == 1 && Two->Campaign.GetRoom().Local == 2);
            RUNNER_CHECK(One->Campaign.GetAudience() == Two->Campaign.GetAudience());
        }

        /// @param elapsed Milliseconds to advance before draining the sockets.
        void Step(std::uint64_t elapsed = 100)
        {
            Time += elapsed;
            for (int pass = 0; pass < 32; ++pass)
            {
                Tick(*One, Time, {});
                Tick(*Two, Time, {});
                Tick(*Host, Time, {});
            }
        }
    };

    /// Whispers reach exactly the sender and intended player. Chat never executes another user's commands.
    void Recipients()
    {
        RoomTest room;
        auto& server = room.Host->Campaign;
        auto& a = room.One->Campaign;
        auto& b = room.Two->Campaign;
        const auto audience = b.GetAudience();
        RUNNER_CHECK(a.Submit("  //kick 2 ", audience) == ChatResult::Sent);
        room.Step();
        for (const auto* node : { &server, &a, &b })
        {
            const auto* line = node->GetChat().Get(0);
            RUNNER_CHECK(line && line->Kind == ChatLine::Style::Squad && line->Text == "/kick 2");
            RUNNER_CHECK(line && line->Name == "[1] Bravo" && node->GetRoom().Members == 7);
        }
        RUNNER_CHECK(a.Submit("/w 2 sala à esquerda", audience) == ChatResult::Sent);
        room.Step();
        RUNNER_CHECK(!server.GetChat().Get(1));
        RUNNER_CHECK(Latest(a).Kind == ChatLine::Style::Outgoing);
        RUNNER_CHECK(Latest(a).Name == "TO [2] Charlie");
        RUNNER_CHECK(Latest(b).Kind == ChatLine::Style::Incoming && Latest(b).Text == "sala à esquerda");
        RUNNER_CHECK(b.Submit("/MUTE 1", audience) == ChatResult::Local);
        RUNNER_CHECK(a.Submit("Muted", audience) == ChatResult::Sent);
        room.Step();
        RUNNER_CHECK(Latest(server).Text == "Muted" && Latest(b).Kind == ChatLine::Style::Notice);
        RUNNER_CHECK(b.Submit("/unmute 1", audience) == ChatResult::Local);
        RUNNER_CHECK(server.Submit("/w 2 form up", audience) == ChatResult::Sent);
        room.Step();
        RUNNER_CHECK(Latest(b).Text == "form up" && Latest(a).Text == "Muted");
        RUNNER_CHECK(b.Submit("/kick 1", audience) == ChatResult::Rejected);
        RUNNER_CHECK(b.Submit("/op 2", audience) == ChatResult::Rejected);
        RUNNER_CHECK(b.Submit("/retry", audience) == ChatResult::Rejected);
        room.Step();
        RUNNER_CHECK(server.GetRoom().Members == 7 && !server.TakeOrder());
        RUNNER_CHECK(b.Submit("/clear", audience) == ChatResult::Local && !b.GetChat().Get(0));
        a.Stop();
        RUNNER_CHECK(!a.GetChat().Get(0));
    }

    /// Try to forge a server delivery, use another seat and replay valid submissions on the real transport.
    void Untrusted()
    {
        RoomTest room;
        auto& server = room.Host->Campaign;
        auto& client = room.One->Campaign;
        const auto sender = room.One->Service.GetContexts().GetContext("multiplayer:campaign").GetLocalClient();
        const auto audience = server.GetAudience();
        using foundry::network::Transport;
        Buffer data{};
        Frame<Kind::Chat> relay;
        relay.Routing = { Kind::Chat, 1, audience[1], audience[0], 100 };
        relay.Payload = Bytes(data).first(Chat{ { 0, audience[0] }, {}, "false host" }.Encode(data));
        RUNNER_CHECK(sender->Send(relay, Transport::TCP));
        Frame<Kind::Say> line;
        line.Routing = { Kind::Say, 2, audience[2], audience[0], 101 };
        line.Payload = Bytes(data).first(Chat{ {}, {}, "wrong sender" }.Encode(data));
        RUNNER_CHECK(sender->Send(line, Transport::TCP));
        line.Routing = { Kind::Say, 1, audience[1], audience[0], 102 };
        RUNNER_CHECK(sender->Send(line, Transport::UDP));
        room.Step();
        RUNNER_CHECK(!server.GetChat().Get(0));
        for (int i = 0; i < 20; ++i)
        {
            line.Routing.Sequence = 110 + i;
            RUNNER_CHECK(sender->Send(line, Transport::TCP));
            RUNNER_CHECK(sender->Send(line, Transport::TCP));
        }
        room.Step();
        RUNNER_CHECK(server.GetChat().Get(3) && !server.GetChat().Get(4));
        RUNNER_CHECK(client.GetChat().Get(3) && !client.GetChat().Get(4));
        room.Step(1000);
        RUNNER_CHECK(sender->Send(line, Transport::TCP));
        room.Step();
        RUNNER_CHECK(!server.GetChat().Get(4));
        ++line.Routing.Sequence;
        RUNNER_CHECK(sender->Send(line, Transport::TCP));
        room.Step();
        RUNNER_CHECK(server.GetChat().Get(4));
    }

    /// Old drafts must not target a replacement, even for moderation. Local ignores also expire.
    void Reuse()
    {
        RoomTest room;
        auto& a = room.One->Campaign;
        auto& b = room.Two->Campaign;
        auto& server = room.Host->Campaign;
        const auto previous = b.GetAudience();
        RUNNER_CHECK(b.Submit("/mute 1", previous) == ChatResult::Local);
        a.Stop();
        room.Step();
        RUNNER_CHECK(a.Start(Role::Guest, Loopback, server.GetRoom().Port, "Delta"));
        room.Step();
        room.Step();
        const auto current = b.GetAudience();
        RUNNER_CHECK(current[1] && previous[1] != current[1]);
        RUNNER_CHECK(server.Submit("/kick 1", previous) == ChatResult::Rejected);
        RUNNER_CHECK(b.Submit("/w 1 secret", previous) == ChatResult::Rejected);
        RUNNER_CHECK(a.Submit("new player", current) == ChatResult::Sent);
        room.Step();
        RUNNER_CHECK(Latest(b).Text == "new player" && !a.GetChat().Get(1));
        RUNNER_CHECK(server.Submit("/kick 1", current) == ChatResult::Local);
        room.Step();
        RUNNER_CHECK(server.GetRoom().Members == 5);
    }

    /// Commands are subject to an operator grant and the order channel's revision.
    void Operator()
    {
        auto host = std::make_unique<Node>(Image);
        auto remote = std::make_unique<Node>(Image);
        auto& server = host->Campaign;
        auto& client = remote->Campaign;
        RUNNER_CHECK(server.StartDedicated(Loopback, 0, "Server"));
        RUNNER_CHECK(client.Start(Role::Guest, Loopback, server.GetRoom().Port, "Bravo"));
        server.SetAdministration({ 0, 5, 2 }, 0);
        Exchange(*host, *remote, 100);
        const auto ids = client.GetAudience();
        RUNNER_CHECK(client.Submit("/start", ids) == ChatResult::Rejected);
        RUNNER_CHECK(server.SetOperator(1, true));
        Exchange(*host, *remote, 200);
        RUNNER_CHECK(client.Submit("/START", ids) == ChatResult::Sent);
        Exchange(*host, *remote, 300);
        auto request = server.TakeOrder();
        RUNNER_CHECK(request && request->Action == Decision::Start && request->Level == 5 && request->Difficulty == 2);
        RUNNER_CHECK(client.Submit("/restart", ids) == ChatResult::Sent);
        RUNNER_CHECK(server.SetOperator(1, false));
        Exchange(*host, *remote, 400);
        RUNNER_CHECK(!server.TakeOrder());
    }

    const Suite Editor(BRUNNER_TEST_NAME, "editing", Editing);      ///< Draft editing.
    const Suite Size(BRUNNER_TEST_NAME, "bounds", Bounds);          ///< Wire and font limits.
    const Suite Limit(BRUNNER_TEST_NAME, "budget", Budget);         ///< Bounded flood control.
    const Suite Message(BRUNNER_TEST_NAME, "format", Format);       ///< Bounds and encoding.
    const Suite Admission(BRUNNER_TEST_NAME, "early", Early);       ///< Entry between updates.
    const Suite Lines(BRUNNER_TEST_NAME, "recipients", Recipients); ///< Squad and direct messages.
    const Suite Abuse(BRUNNER_TEST_NAME, "untrusted", Untrusted);   ///< Remote claims and limits.
    const Suite Seats(BRUNNER_TEST_NAME, "reuse", Reuse);           ///< Recycled seat.
    const Suite Orders(BRUNNER_TEST_NAME, "operator", Operator);    ///< Mission permissions.
}
