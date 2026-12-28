#include "network/Nodes.hpp"

#include <multiplayer/radio/Codec.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::protocol;
    using namespace multiplayer::testing;
    using namespace multiplayer::radio;
    using runner::tests::Suite;

    /// @param codec Continuous microphone stream.
    /// @param pitch Frequency of the synthetic input in hertz.
    /// @return A real compressed test frame.
    Voice Tone(Encoder& codec, unsigned pitch = 600)
    {
        Block samples;
        for (std::size_t i = 0; i < samples.size(); ++i)
            samples[i] = 0.23f * std::sin(2.f * std::numbers::pi_v<float> * i * pitch / Voice::Rate);
        const auto packet = codec.Encode(samples);
        RUNNER_CHECK(packet && packet->Size > 1 && Validate(Kind::Radio, packet->Payload()));
        return *packet;
    }

    /// Reject unsupported durations, stereo, extra frames, empty and unbounded payloads.
    void Bounds()
    {
        RUNNER_CHECK(PathFor(Kind::Radio) == foundry::network::Transport::UDP);
        RUNNER_CHECK(!Voice::Valid({}));
        RUNNER_CHECK(Voice::Valid(Voice{}.Payload()));
        std::array<std::uint8_t, Voice::Limit + 1> bytes{};
        bytes[0] = 8;
        RUNNER_CHECK(!Voice::Valid(bytes));
        RUNNER_CHECK(!Voice::Valid(Bytes(bytes).first(1)));
        for (auto code : { 0, 9, 10, 11, 12, 16, 24 })
        {
            bytes[0] = static_cast<std::uint8_t>(code);
            RUNNER_CHECK(!Validate(Kind::Radio, Bytes(bytes).first(24)));
        }
        Encoder encoder;
        RUNNER_CHECK(encoder.IsReady() && !encoder.End());
        for (unsigned n = 0; n < 100; ++n)
            Tone(encoder, (n + 1) * 48);
        const auto end = encoder.End();
        RUNNER_CHECK(end && end->Serial == 101 && end->Size == 1 && !encoder.End());
        RUNNER_CHECK(Tone(encoder).Serial == 102);
    }

    /// Delay, reordering, wrap and bounded loss repair use the speech clock alone.
    void Loss()
    {
        Encoder encoder;
        Receiver speaker;
        Block out{};
        auto a = Tone(encoder);
        auto b = Tone(encoder);
        auto c = Tone(encoder);
        auto d = Tone(encoder);
        a.Serial = UINT32_MAX - 2;
        b.Serial = UINT32_MAX - 1;
        c.Serial = UINT32_MAX;
        d.Serial = 0;
        speaker.Push(b);
        speaker.Push(a);
        speaker.Push(b);
        for (int i = 0; i < 3; ++i)
            RUNNER_CHECK(speaker.Render(out) == Signal::Quiet);
        RUNNER_CHECK(speaker.Render(out) == Signal::Voice);
        speaker.Push(d);
        RUNNER_CHECK(speaker.Render(out) == Signal::Voice);
        RUNNER_CHECK(speaker.Render(out) == Signal::Repaired);
        speaker.Push(c);
        RUNNER_CHECK(speaker.Render(out) == Signal::Voice);
        RUNNER_CHECK(*std::ranges::max_element(out) > 0.04f);
        RUNNER_CHECK(speaker.Render(out) == Signal::Repaired);
        RUNNER_CHECK(speaker.Render(out) == Signal::Repaired);
        RUNNER_CHECK(speaker.Render(out) == Signal::Release);
        RUNNER_CHECK(speaker.Render(out) == Signal::Quiet);
        RUNNER_CHECK(std::ranges::all_of(out, [](float s)
        {
            return s == 0;
        }));
        speaker.Reset();
        speaker.Push(Tone(encoder));
        speaker.Push(*encoder.End());
        speaker.Push(Tone(encoder));
        speaker.Push(*encoder.End());
        for (int i = 0; i < 3; ++i)
            RUNNER_CHECK(speaker.Render(out) == Signal::Quiet);
        RUNNER_CHECK(speaker.Render(out) == Signal::Voice && speaker.Render(out) == Signal::Release);
        RUNNER_CHECK(speaker.Render(out) == Signal::Voice && speaker.Render(out) == Signal::Release);
        speaker.Push(Tone(encoder));
        speaker.Reset();
        for (int i = 0; i < 10; ++i)
            RUNNER_CHECK(speaker.Render(out) == Signal::Quiet);
    }

    /// One speaker cannot consume unbounded storage or spend the gameplay budget.
    void Budget()
    {
        session::VoiceInbox inbox;
        const auto marker = Voice{};
        for (std::uint32_t i = 0; i < 8; ++i)
            RUNNER_CHECK(inbox.Accept(i, marker.Payload(), 100, true));
        RUNNER_CHECK(!inbox.Accept(9, marker.Payload(), 100, true));
        RUNNER_CHECK(!inbox.Accept(7, marker.Payload(), 200, true));
        RUNNER_CHECK(inbox.Accept(9, marker.Payload(), 200, true));
        RUNNER_CHECK(inbox.Accept(8, marker.Payload(), 200, true));
        const auto oldest = inbox.Take();
        RUNNER_CHECK(oldest && oldest->Serial == 2);
        inbox.Discard();
        RUNNER_CHECK(!inbox.Take() && !inbox.Accept(8, marker.Payload(), 500, true));
        RUNNER_CHECK(inbox.Accept(40, marker.Payload(), 1000, false));
        RUNNER_CHECK(!inbox.Take() && !inbox.Accept(11, marker.Payload(), 1020, true));
    }

    /// @param dedicated Relay without a local human when true.
    void Relay(bool dedicated)
    {
        auto host = std::make_unique<Node>(Image);
        auto first = std::make_unique<Node>(Image);
        auto second = std::make_unique<Node>(Image);
        auto& h = host->Campaign;
        auto& a = first->Campaign;
        auto& b = second->Campaign;
        RUNNER_CHECK(dedicated ? h.StartDedicated(Loopback, 0, "Server") : h.Start(Role::Host, Loopback, 0, "Host"));
        auto step = [&](std::uint64_t time)
        {
            for (int i = 0; i < 64; ++i)
            {
                Tick(*host, time, {});
                Tick(*first, time, {});
                Tick(*second, time, {});
            }
        };
        RUNNER_CHECK(a.Start(Role::Guest, Loopback, h.GetRoom().Port, "First"));
        step(100);
        RUNNER_CHECK(b.Start(Role::Guest, Loopback, h.GetRoom().Port, "Second"));
        step(200);
        step(250);
        RUNNER_CHECK(a.GetAudience() == b.GetAudience());
        RUNNER_CHECK(a.GetRoom().Local == 1 && b.GetRoom().Local == 2);
        Encoder encoder;
        const auto frame = Tone(encoder);
        RUNNER_CHECK(a.Speak(frame) && a.Speak(frame));
        step(300);
        RUNNER_CHECK(!a.Listen(1) && !a.Listen(0) && !b.Listen(0));
        const auto delivered = b.Listen(1);
        RUNNER_CHECK(delivered && delivered->Serial == frame.Serial && std::ranges::equal(delivered->Payload(), frame.Payload()));
        RUNNER_CHECK(!b.Listen(1) && h.Listen(1).has_value() != dedicated);
        RUNNER_CHECK(h.Speak(frame) != dedicated);
        step(400);
        RUNNER_CHECK(a.Listen(0).has_value() != dedicated && b.Listen(0).has_value() != dedicated);
        const auto audience = a.GetAudience();
        const auto sender = first->Service.GetContexts().GetContext("multiplayer:campaign").GetLocalClient();
        Frame<Kind::Radio> packet;
        packet.Payload = frame.Payload();
        packet.Routing = { Kind::Radio, 2, audience[2], audience[0], 20 };
        RUNNER_CHECK(sender->Send(packet, foundry::network::Transport::UDP));
        packet.Routing = { Kind::Radio, 1, audience[1], audience[0], 20 };
        RUNNER_CHECK(sender->Send(packet, foundry::network::Transport::TCP));
        step(500);
        RUNNER_CHECK(!h.Listen(1) && !h.Listen(2) && !b.Listen(1));
        RUNNER_CHECK(b.Submit("/mute 1", b.GetAudience()) == session::ChatResult::Local);
        RUNNER_CHECK(!b.GetSpeakers()[1]);
        RUNNER_CHECK(a.Speak(Tone(encoder)));
        step(600);
        RUNNER_CHECK(!b.Listen(1) && h.Listen(1).has_value() != dedicated);
        a.Stop();
        step(700);
        RUNNER_CHECK(a.Start(Role::Guest, Loopback, h.GetRoom().Port, "Replacement"));
        step(800);
        step(850);
        RUNNER_CHECK(a.GetRoom().Local == 1 && b.GetSpeakers()[1] && b.GetSpeakers()[1] != audience[1]);
        RUNNER_CHECK(a.Speak(frame));
        step(900);
        RUNNER_CHECK(b.Listen(1));
    }

    const Suite Wire(BRUNNER_TEST_NAME, "bounds", Bounds);  ///< One mono frame.
    const Suite Repair(BRUNNER_TEST_NAME, "loss", Loss);    ///< Reordering and concealment.
    const Suite Limit(BRUNNER_TEST_NAME, "budget", Budget); ///< Rate and memory limits.
    const Suite Ordinary(BRUNNER_TEST_NAME, "listen", []
    {
        Relay(false);
    }); ///< Playing server.
    const Suite Dedicated(BRUNNER_TEST_NAME, "dedicated", []
    {
        Relay(true);
    }); ///< Headless relay.
}
