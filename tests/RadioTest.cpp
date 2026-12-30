#include "network/Nodes.hpp"

#include <multiplayer/radio/Acoustics.hpp>
#include <multiplayer/radio/Codec.hpp>
#include <multiplayer/radio/RoomEffect.hpp>
#include <multiplayer/radio/RoomProbe.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <vector>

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
        RUNNER_CHECK(!b.GetSpeakers()[1] && b.IsMuted(1));
        RUNNER_CHECK(!b.SetMuted(1, audience[1] + 1, false) && b.IsMuted(1));
        RUNNER_CHECK(!b.SetMuted(2, audience[2], true));
        RUNNER_CHECK(b.SetMuted(1, audience[1], false) && !b.IsMuted(1));
        RUNNER_CHECK(b.SetMuted(1, audience[1], true));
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

    /// Opening syllables, quiet tails, gain changes and consent boundaries.
    void Activation()
    {
        VoiceGate gate;
        Preferences options;
        Block sample{};
        RUNNER_CHECK(gate.Process(sample, options).size() == 1);
        options.Input = Mode::ListenOnly;
        sample.fill(.8f);
        RUNNER_CHECK(gate.Process(sample, options).empty() && !gate.IsOpen());
        options.Input = Mode::VoiceActivity;
        for (const auto quiet : { .001f, .003f, .004f })
        {
            sample.fill(quiet);
            RUNNER_CHECK(gate.Process(sample, options).empty());
        }
        sample.fill(.014f);
        const auto started = gate.Process(sample, options);
        RUNNER_CHECK(started.size() == 3 && started[0][0] == .003f && started[1][0] == .004f && started[2][0] == .014f);
        sample.fill(.007f);
        for (int i = 0; i < 20; ++i)
            RUNNER_CHECK(gate.Process(sample, options).size() == 1);
        sample.fill(0.f);
        for (int i = 0; i < 14; ++i)
            RUNNER_CHECK(!gate.Process(sample, options).empty());
        RUNNER_CHECK(gate.Process(sample, options).empty() && !gate.IsOpen());
        gate.Reset();
        options.Gain = 2.f;
        sample.fill(.006f);
        RUNNER_CHECK(gate.Process(sample, options).size() == 1);

        // The new threshold must take effect even if continuous room
        // noise is above the release level of the previous transmission.
        options.Threshold = .018f;
        RUNNER_CHECK(gate.Process(sample, options).empty() && !gate.IsOpen());
        options.Input = Mode::PushToTalk;
        RUNNER_CHECK(gate.Process(sample, options).size() == 1);
        options.Input = Mode::VoiceActivity;
        RUNNER_CHECK(gate.Process(sample, options).empty());
        sample.fill(.011f);
        RUNNER_CHECK(gate.Process(sample, options).size() == 2);
        options.Gain = 1.f;
        RUNNER_CHECK(gate.Process(sample, options).empty());
        options.Volume = 0.f;
        sample.fill(.025f);
        RUNNER_CHECK(gate.Process(sample, options).size() == 2);
    }

    /// One continuous transmission crosses the boundary twice, including room and elevation changes.
    void Distance()
    {
        SoundField field;
        field.Nearby = 1;
        Preferences options;
        Acoustics speaker;
        const auto distant = [&](float distance)
        {
            field.Heads[0] = { 0, 0, distance };
            return speaker.Locate(field, 0, options.Distance);
        };
        RUNNER_CHECK(!distant(50.f));
        RUNNER_CHECK(distant(50.01f));
        RUNNER_CHECK(distant(49.f));
        RUNNER_CHECK(distant(45.01f));
        RUNNER_CHECK(!distant(45.f));
        RUNNER_CHECK(!distant(49.f));
        field.Heads[0][1] = 12;
        RUNNER_CHECK(speaker.Locate(field, 0, 50));
        speaker.Reset();
        RUNNER_CHECK(!distant(49.f));
        field.Nearby = 0;
        RUNNER_CHECK(distant(1.f));
        field.Nearby = 1;
        RUNNER_CHECK(speaker.Locate(field, 0, 0));
    }

    /// Ear gains rotate with the listener. Both routes share the room bus and the transition stays continuous.
    void Spatial()
    {
        SoundField field;
        field.Nearby = 1;
        field.Heads[0] = { 2, 0, 0 };
        Block samples;
        samples.fill(.25f);
        Preferences options;
        options.Colour = false;
        Acoustics speaker;
        ReceiverCues cues;
        OutputBlock result;
        auto render = [&]
        {
            result = {};
            speaker.Locate(field, 0, options.Distance);
            speaker.Add(samples, Signal::Voice, options, cues, result);
        };
        render();
        RUNNER_CHECK(result.Right.back() > 2.f * result.Left.back() && result.Room.back() > 0.f);
        field.Listener.Front[2] = -1;
        render();
        RUNNER_CHECK(result.Left.back() > 2.f * result.Right.back());
        const float previous = result.Left.back();
        field.Nearby = 0;
        render();
        RUNNER_CHECK(std::abs(previous - result.Left[0]) < .001f && result.Left.back() > result.Right.back());
        for (int i = 0; i < 3; ++i)
            render();
        RUNNER_CHECK(result.Left.back() == .25f && result.Right.back() == .25f && result.Room.back() > 0.f);
        options.Reverb = 0;
        speaker.Reset();
        field.Nearby = 1;
        field.Surround = true;
        field.Heads[0] = { 0, 0, 4 };
        render();
        RUNNER_CHECK(result.RearLeft.back() > result.Left.back() && result.Room.back() == 0.f);
    }

    /// Measure the receiver passband without an asset bank, including the effects bus.
    void Narrowband()
    {
        const auto energy = [](float frequency, bool nearby, bool filter, float gain)
        {
            SoundField field;
            field.Nearby = nearby ? 1 : 0;
            field.Heads[0] = { 0, 0, 2 };
            Preferences options;
            options.Colour = filter;
            Acoustics speaker;
            ReceiverCues cues;
            speaker.Locate(field, 0, options.Distance);
            OutputBlock result;
            Block signal;
            for (unsigned frame = 0; frame < 4; ++frame)
            {
                for (std::size_t i = 0; i < signal.size(); ++i)
                    signal[i] = .13f * std::sin(2.f * std::numbers::pi_v<float> * frequency * (i + frame * signal.size()) / Voice::Rate);
                result = {};
                speaker.Add(signal, Signal::Voice, options, cues, result, gain);
            }
            float dry = 0.f, wet = 0.f;
            for (std::size_t i = 0; i < signal.size(); ++i)
            {
                dry += result.Left[i] * result.Left[i];
                wet += result.Room[i] * result.Room[i];
            }
            RUNNER_CHECK(std::abs(wet - dry * options.Reverb * options.Reverb) < .001f);
            return std::sqrt(dry / signal.size());
        };
        const float speech = energy(1000, false, true, 1.f);
        RUNNER_CHECK(speech > .08f && speech < .14f);
        RUNNER_CHECK(energy(100, false, true, 1.f) < speech * .25f);
        RUNNER_CHECK(energy(12000, false, true, 1.f) < speech * .25f);
        RUNNER_CHECK(energy(12000, false, false, 1.f) > .08f);
        RUNNER_CHECK(energy(12000, true, true, 1.f) == energy(12000, true, false, 1.f));
        RUNNER_CHECK(energy(1000, false, true, 0.f) == 0.f);
        RUNNER_CHECK(std::abs(energy(1000, false, true, .5f) - speech * .5f) < .0001f);
    }

    /// Volume is local and survives a mute, but never transfers to another occupant of a seat.
    void Listener()
    {
        PlayerVolume level;
        RUNNER_CHECK(level.Apply(0, false) == 0.f);
        RUNNER_CHECK(level.Apply(21, false) == 1.f);
        level.Percent = 50;
        RUNNER_CHECK(level.Apply(21, false) == .5f);
        RUNNER_CHECK(level.Apply(21, true) == 0.f);
        RUNNER_CHECK(level.Apply(21, false) == .5f);
        RUNNER_CHECK(level.Apply(22, false) == 1.f);
        level.Percent = PlayerVolume::Maximum;
        RUNNER_CHECK(level.Apply(22, false) == 1.5f);
        RUNNER_CHECK(level.Apply(0, false) == 0.f && level.Percent == 100);
    }

    /// Measure the receiver alone without the speech or music masking a one-sample click.
    void Squelch()
    {
        auto cues = ReceiverCues::Read({});
        RUNNER_CHECK(cues.Get(0, true).empty() && cues.Get(1, false).empty());
        // A bank with valid offsets and unrelated content must never play arbitrary dialogue.
        cues = ReceiverCues::Read(std::vector<std::byte>(3506176, std::byte{ 0x12 }));
        RUNNER_CHECK(cues.Get(1, true).empty() && cues.Get(0, false).empty());
        Acoustics speaker;
        SoundField field;
        Preferences options;
        const auto render = [&](Signal signal)
        {
            OutputBlock block = {};
            speaker.Locate(field, 0, options.Distance);
            speaker.Add({}, signal, options, cues, block);
            float energy = 0.f;
            for (std::size_t i = 0; i < block.Left.size(); ++i)
            {
                const float sample = block.Left[i];
                RUNNER_CHECK(block.Right[i] == sample && std::abs(sample) < .3f);
                RUNNER_CHECK(std::abs(block.Room[i] - sample * options.Reverb) < .00001f);
                energy += sample * sample;
            }
            return std::sqrt(energy / block.Left.size());
        };
        RUNNER_CHECK(render(Signal::Quiet) == 0.f);
        RUNNER_CHECK(!render(Signal::Voice) && !render(Signal::Release) && !speaker.HasTail());
        Block speech;
        speech.fill(.15f);
        OutputBlock voice;
        speaker.Add(speech, Signal::Voice, options, cues, voice);
        RUNNER_CHECK(voice.Left[3] > .05f && voice.Left[3] != speech[3]);
        speaker.Reset();
        // One available recording of either edge is enough. Both seats can use it.
        cues.Starts[1].resize(9 * Voice::Samples, .03f);
        cues.Ends[0].resize(18 * Voice::Samples, .04f);
        RUNNER_CHECK(cues.Get(0, false).data() == cues.Starts[1].data());
        RUNNER_CHECK(cues.Get(1, true).data() == cues.Ends[0].data());
        for (unsigned i = 0; i < 9; ++i)
            RUNNER_CHECK(render(i == 1 ? Signal::Repaired : Signal::Voice) > .01f);
        RUNNER_CHECK(render(Signal::Voice) == 0.f);
        RUNNER_CHECK(render(Signal::Release) > .012f);
        for (unsigned i = 0; i < 17; ++i)
            RUNNER_CHECK(speaker.HasTail() && render(Signal::Quiet) > .001f);
        RUNNER_CHECK(!speaker.HasTail() && render(Signal::Quiet) == 0.f);
        RUNNER_CHECK(render(Signal::Voice) > 0.f && render(Signal::Release) > 0.f);
        RUNNER_CHECK(render(Signal::Voice) > 0.f && !speaker.HasTail());
        RUNNER_CHECK(render(Signal::Release) > 0.f);
        speaker.Reset();
        RUNNER_CHECK(!speaker.HasTail() && !render(Signal::Quiet));
        options.Colour = false;
        RUNNER_CHECK(!render(Signal::Voice) && !render(Signal::Release) && !speaker.HasTail());
        options.Colour = true;
        field.Nearby = 1;
        field.Heads[0] = { 0, 0, 1 };
        RUNNER_CHECK(!render(Signal::Voice) && !render(Signal::Release) && !speaker.HasTail());
    }

    /// Only nearby cover counts. One tree and an open sky never become a room.
    void Enclosures()
    {
        RoomProbe::Distances cover = { { 22, 22, 22, 22, 22 }, { 22, 22, 22, 22 } };
        RUNNER_CHECK(RoomProbe::Classify(cover) == Space::Open);
        cover.Walls[0] = cover.Roof[0] = 1.f;
        RUNNER_CHECK(RoomProbe::Classify(cover) == Space::Open);
        cover.Walls = { 1, 4, 22, 2, 5 };
        RUNNER_CHECK(RoomProbe::Classify(cover) == Space::Sheltered);
        cover.Roof = { 2, 2, 2, 22 };
        RUNNER_CHECK(RoomProbe::Classify(cover) == Space::Enclosed);
        cover.Roof = { 12, 12, 12, 10 };
        RUNNER_CHECK(RoomProbe::Classify(cover) == Space::Hall);
    }

    /// Check each room's direct and delayed paths and discard old talkers completely on mute.
    void Reflections()
    {
        RoomEffect effect;
        OutputBlock sample;
        sample.Room.front() = .5f;
        sample.Active = 1;
        RUNNER_CHECK(!effect.Render(sample, Space::Native, false) && sample.Room.front() == .5f);
        const auto measure = [&](Space room, bool surround)
        {
            effect.Reset();
            float power = 0.f;
            float rear = 0.f;
            bool tail = true;
            unsigned blocks = 0;
            while (tail && blocks < 120)
            {
                sample = {};
                if (blocks++ == 0)
                {
                    sample.Room.front() = .5f;
                    sample.Active = 1;
                }
                tail = effect.Render(sample, room, surround);
                RUNNER_CHECK(!sample.Room.front());
                for (std::size_t i = 0; i < sample.Left.size(); ++i)
                {
                    power += sample.Right[i] * sample.Right[i];
                    rear += sample.RearRight[i] * sample.RearRight[i];
                }
            }
            RUNNER_CHECK(blocks > 5 && !tail && power > 0.f);
            RUNNER_CHECK((rear > 0.f) == surround);
            return power;
        };
        const auto field = measure(Space::Open, false);
        RUNNER_CHECK(measure(Space::Enclosed, false) > field);
        RUNNER_CHECK(measure(Space::Hall, true) > field);
        RUNNER_CHECK(measure(Space::Sheltered, false) > field);
        sample = {};
        sample.Room.front() = 1.f;
        sample.Active = 1;
        RUNNER_CHECK(effect.Render(sample, Space::Hall, false));
        effect.Reset();
        sample = {};
        RUNNER_CHECK(!effect.Render(sample, Space::Hall, false));
        RUNNER_CHECK(std::ranges::all_of(sample.Left, [](float value)
        {
            return value == 0.f;
        }));
    }

    const Suite Cover(BRUNNER_TEST_NAME, "enclosures", Enclosures);  ///< Listener geometry.
    const Suite Echo(BRUNNER_TEST_NAME, "reflections", Reflections); ///< Tail and bus selection.
    const Suite Detect(BRUNNER_TEST_NAME, "activation", Activation); ///< Voice activity and privacy.
    const Suite Proximity(BRUNNER_TEST_NAME, "distance", Distance);  ///< Per-talker hysteresis.
    const Suite Routing(BRUNNER_TEST_NAME, "spatial", Spatial);      ///< Orientation and room sends.
    const Suite Filter(BRUNNER_TEST_NAME, "narrowband", Narrowband); ///< Distance and receiver colour.
    const Suite Volume(BRUNNER_TEST_NAME, "listener", Listener);     ///< Per-participant levels and slot reuse.
    const Suite Static(BRUNNER_TEST_NAME, "squelch", Squelch);       ///< Local receiver sound and expiry.
    const Suite Wire(BRUNNER_TEST_NAME, "bounds", Bounds);           ///< One mono frame.
    const Suite Repair(BRUNNER_TEST_NAME, "loss", Loss);             ///< Reordering and concealment.
    const Suite Limit(BRUNNER_TEST_NAME, "budget", Budget);          ///< Rate and memory limits.
    const Suite Ordinary(BRUNNER_TEST_NAME, "listen", []
    {
        Relay(false);
    }); ///< Playing server.
    const Suite Dedicated(BRUNNER_TEST_NAME, "dedicated", []
    {
        Relay(true);
    }); ///< Headless relay.
}
