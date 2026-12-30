#include "network/Nodes.hpp"

#include <multiplayer/radio/Codec.hpp>

#include <algorithm>
#include <memory>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::testing;
    using namespace multiplayer::protocol;
    using runner::tests::Suite;
    using Signal = ScreenSignal;

    /// Every selectable pair has one wire representation. Unsupported canvases fail before decoding.
    void Envelopes()
    {
        RUNNER_CHECK(PathFor(Kind::Share) == foundry::network::Transport::TCP);
        RUNNER_CHECK(PathFor(Kind::Playback) == foundry::network::Transport::UDP);
        std::array<std::uint8_t, Signal::Size> signal = {};
        for (int height : { 360, 720, 1080, 1440 })
            for (int rate : { 15, 30, 60 })
            {
                Signal offer = { 2, 1, 3, { height * 16 / 9, height, rate }, Signal::Sound | Signal::Audio };
                offer.Encode(signal);
                RUNNER_CHECK(Validate(Kind::Share, signal));
                const auto result = Signal::Decode(signal);
                RUNNER_CHECK(result && result->Quality == offer.Quality);
                RUNNER_CHECK(result->Accepts(1, 3, Signal::Audio));
                RUNNER_CHECK(!result->Accepts(1, 3, Signal::Video) && !result->Accepts(1, 4, Signal::Audio));
                for (unsigned i = 0; i < signal.size(); ++i)
                    RUNNER_CHECK(!Validate(Kind::Share, Bytes(signal).first(i)));
                signal[15] |= Signal::Refresh;
                RUNNER_CHECK(!Validate(Kind::Share, signal));
                signal[15] = Signal::Video;
                signal[14] = 0;
                RUNNER_CHECK(!Validate(Kind::Share, signal));
                signal[14] = 30;
                Write(signal, 12, std::uint16_t{ 1441 });
                RUNNER_CHECK(!Validate(Kind::Share, signal));
            }
        Signal{}.Encode(signal);
        RUNNER_CHECK(Validate(Kind::Share, signal));
        for (const unsigned bit : { 1, 2, 4, 8, 16, 32, 64, 128 })
        {
            signal.back() = static_cast<std::uint8_t>(bit);
            RUNNER_CHECK(!Validate(Kind::Share, signal));
        }

        auto frame = std::make_unique<ScreenPicture>();
        frame->Route = 1;
        frame->Sender = 100;
        frame->Recipient = 101;
        frame->Stream = 1;
        std::vector<std::uint8_t> data(ScreenPicture::Chunk, 1);
        frame->Data = data;
        for (const auto size : { 0u, 1u, 524289u, 0xFFFFFFFFu })
        {
            frame->Total = size;
            RUNNER_CHECK(!frame->IsValid());
        }
        frame->Total = ScreenPicture::Limit;
        RUNNER_CHECK(frame->IsValid());
        frame->Offset = 3;
        RUNNER_CHECK(!frame->IsValid());
        frame->Offset = (ScreenPicture::Limit / ScreenPicture::Chunk) * ScreenPicture::Chunk;
        RUNNER_CHECK(!frame->IsValid());
        frame->Data = Bytes(data).first(frame->Total - frame->Offset);
        RUNNER_CHECK(frame->IsValid());
        frame->Route = 0;
        RUNNER_CHECK(!frame->IsValid());
    }

    /// @param dedicated True to relay with no local human.
    void Relay(bool dedicated)
    {
        auto host = std::make_unique<Node>(Image);
        auto first = std::make_unique<Node>(Image);
        auto second = std::make_unique<Node>(Image);
        auto other = std::make_unique<Node>(Image);
        auto& h = host->Campaign;
        RUNNER_CHECK(dedicated ? h.StartDedicated(Loopback, 0, "Server") : h.Start(Role::Host, Loopback, 0, "Host"));
        auto step = [&](std::uint64_t now)
        {
            for (int i = 0; i < 48; ++i)
            {
                Tick(*host, now, {});
                Tick(*first, now, {});
                Tick(*second, now, {});
                Tick(*other, now, {});
            }
        };
        auto join = [&](Node& guest, const char* name, std::uint64_t now)
        {
            RUNNER_CHECK(guest.Campaign.Start(Role::Guest, Loopback, h.GetRoom().Port, name));
            step(now);
        };
        join(*first, "Source", 100);
        join(*second, "Audio", 200);
        join(*other, "Video", 300);
        auto& local = h.GetSharing();
        auto& a = first->Campaign.GetSharing();
        auto& b = second->Campaign.GetSharing();
        auto& c = other->Campaign.GetSharing();
        RUNNER_CHECK(!a.Publish({ 640, 360, 61 }, true));
        RUNNER_CHECK(a.Publish({ 2560, 1440, 60 }, true));
        RUNNER_CHECK(!a.Publish({}, true));
        step(400);
        const auto grant = b.GetOffer(1);
        RUNNER_CHECK(grant.Stream && grant.Quality.Height == 1440 && !a.GetAudience());
        RUNNER_CHECK(!a.Watch(1, true, true) && !b.Watch(1, false, false) && !b.Watch(Unassigned, true, true));
        RUNNER_CHECK(b.Watch(1, false, true));
        step(500);
        RUNNER_CHECK(a.GetAudience() == Signal::Audio && !a.TakeRefresh());
        const std::vector<std::byte> expected(ScreenPicture::Chunk * 2 + 117, std::byte{ 45 });
        auto data = expected;
        RUNNER_CHECK(!a.Submit(data, true));
        radio::Encoder encoder(radio::Encoder::Mode::Playback);
        const auto sound = encoder.Encode(radio::Block{});
        RUNNER_CHECK(sound);
        a.Play(*sound);
        step(600);
        RUNNER_CHECK(b.Listen() && !c.Listen() && !local.Listen());
        RUNNER_CHECK(c.Watch(1, true, false));
        step(700);
        RUNNER_CHECK(a.GetAudience() == (Signal::Video | Signal::Audio) && a.TakeRefresh());
        RUNNER_CHECK(!a.TakeRefresh());
        RUNNER_CHECK(a.Submit(data, true));
        step(800);
        bool key = false;
        RUNNER_CHECK(c.Read(data, key) && key && data == expected);
        RUNNER_CHECK(!b.Read(data, key) && !local.Read(data, key));
        b.Leave();
        step(900);
        RUNNER_CHECK(a.GetAudience() == Signal::Video);
        RUNNER_CHECK(a.Submit(data, false));
        step(1000);
        RUNNER_CHECK(c.Read(data, key) && !key && data == expected);
        RUNNER_CHECK(local.Watch(1, true, true) != dedicated);
        if (!dedicated)
        {
            step(1100);
            RUNNER_CHECK(a.TakeRefresh());
            RUNNER_CHECK(a.Submit(data, true));
            step(1200);
            RUNNER_CHECK(local.Read(data, key) && key && data == expected);
            RUNNER_CHECK(c.Read(data, key) && data == expected);
            local.Leave();
        }
        c.Leave();
        step(1300);
        RUNNER_CHECK(!a.GetAudience() && !a.Submit(data, true));
        RUNNER_CHECK(c.Watch(1, true, true));
        step(1400);
        a.Withdraw();
        step(1500);
        RUNNER_CHECK(c.GetSource() == Unassigned);
        RUNNER_CHECK(a.Publish({}, false));
        step(1600);
        RUNNER_CHECK(!a.GetAudience() && c.GetOffer(1).Stream != grant.Stream);
        RUNNER_CHECK(!c.Watch(1, false, true) && c.Watch(1, true, true));
        step(1700);
        RUNNER_CHECK(a.GetAudience() == Signal::Video);
        other->Campaign.Stop();
        step(1800);
        RUNNER_CHECK(!a.GetAudience());
        join(*other, "Replacement", 1900);
        step(2300);
        RUNNER_CHECK(!a.GetAudience() && c.GetSource() == Unassigned);
        RUNNER_CHECK(c.Watch(1, true, false));
        step(2400);
        first->Campaign.Stop();
        step(2500);
        RUNNER_CHECK(c.GetSource() == Unassigned && !c.GetOffer(1).Stream);
        if (!dedicated)
        {
            RUNNER_CHECK(local.Publish({}, false));
            step(2600);
            RUNNER_CHECK(b.Watch(0, true, false));
            step(2700);
            RUNNER_CHECK(local.GetAudience() == Signal::Video && local.Submit(data, true));
            step(2800);
            RUNNER_CHECK(b.Read(data, key) && key && data == expected);
        }
        else
            RUNNER_CHECK(!local.Publish({}, false));
    }

    /// A large initial picture must make progress behind 60 fps capture on a 30 Hz game.
    /// Changing format at a large uptime must not reuse a budget scaled to the old rate.
    void Pacing()
    {
        auto host = std::make_unique<Node>(Image);
        auto viewer = std::make_unique<Node>(Image);
        auto& server = host->Campaign;
        auto& client = viewer->Campaign;
        auto& sender = server.GetSharing();
        auto& listener = client.GetSharing();
        std::uint64_t now = 50'000'000;
        RUNNER_CHECK(server.Start(Role::Host, Loopback, 0, "Source"));
        RUNNER_CHECK(client.Start(Role::Guest, Loopback, server.GetRoom().Port, "Receiver"));
        Exchange(*host, *viewer, now);
        RUNNER_CHECK(sender.Publish({ 2560, 1440, 60 }, true));
        Exchange(*host, *viewer, now += 100);
        RUNNER_CHECK(listener.Watch(0, true, true));
        Exchange(*host, *viewer, now += 100);

        std::vector<std::byte> bytes;
        unsigned received = 0;
        bool key = false;
        for (unsigned tick = 0; tick < 16; ++tick)
        {
            now += 34;
            if (tick < 12)
                for (unsigned index = tick * 2; index < tick * 2 + 2; ++index)
                {
                    bytes.assign(index ? 32'000 : ScreenPicture::Limit, static_cast<std::byte>(index));
                    RUNNER_CHECK(sender.Submit(bytes, !index));
                }
            // Process socket completions between title ticks. Polling a socket
            // must not give the sender a second chance to flush its media.
            Tick(*host, now, {});
            for (unsigned poll = 0; poll < 32; ++poll)
            {
                host->Service.Poll();
                viewer->Service.Poll();
            }
            Tick(*viewer, now, {});
            while (listener.Read(bytes, key))
            {
                RUNNER_CHECK(key == !received);
                RUNNER_CHECK(bytes.size() == (received ? 32'000 : ScreenPicture::Limit));
                RUNNER_CHECK(std::ranges::all_of(bytes, [&](std::byte value)
                {
                    return value == static_cast<std::byte>(received);
                }));
                ++received;
            }
        }
        RUNNER_CHECK(received == 24);
        listener.Leave();
        Exchange(*host, *viewer, now += 100);
        RUNNER_CHECK(sender.TakeReleased() == (Signal::Audio | Signal::Video));
        RUNNER_CHECK(!sender.TakeReleased());
        sender.Withdraw();
        Exchange(*host, *viewer, now += 100);
        RUNNER_CHECK(sender.Publish({ 640, 360, 15 }, false));
        Exchange(*host, *viewer, now += 100);
        RUNNER_CHECK(listener.Watch(0, true, false));
        Exchange(*host, *viewer, now += 100);
        bytes.assign(7000, std::byte{ 51 });
        RUNNER_CHECK(sender.Submit(bytes, true));
        Exchange(*host, *viewer, now += 100);
        RUNNER_CHECK(listener.Read(bytes, key) && key && bytes.size() == 7000);
        const auto membership = sender.GetMembership();
        server.Stop();
        RUNNER_CHECK(sender.GetMembership() != membership);
        RUNNER_CHECK(!sender.GetAudience() && sender.GetSource() == Unassigned);
        RUNNER_CHECK(server.Start(Role::Host, Loopback, 0, "Next"));
        RUNNER_CHECK(!sender.GetOffer(0).Stream && !sender.TakeRefresh());
    }

    const Suite Limits(BRUNNER_TEST_NAME, "pacing", Pacing);    ///< Reliable stream pacing and reconfiguration.
    const Suite Bounds(BRUNNER_TEST_NAME, "bounds", Envelopes); ///< Canvas and chunk limits.
    const Suite Host(BRUNNER_TEST_NAME, "listen", []
    {
        Relay(false);
    }); ///< Human host can send, receive and relay.
    const Suite Dedicated(BRUNNER_TEST_NAME, "dedicated", []
    {
        Relay(true);
    }); ///< A dedicated host only forwards requested components.
}
