#include <multiplayer/campaign/Volume.hpp>
#include <multiplayer/protocol/Packet.hpp>
#include <multiplayer/session/Movement.hpp>

#include <runner/tests/Suite.hpp>

#include <limits>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::protocol;
    using runner::tests::Suite;
    using session::Movement;

    /// Sustained native movement must work independently of the guest's frame rate.
    void Rates()
    {
        for (const unsigned fps : { 10, 15, 20, 24, 30, 45, 60, 120, 240 })
        {
            Movement track;
            track.Place({}, 1000);
            for (unsigned frame = 1; frame <= 10 * fps; ++frame)
            {
                const auto seconds = static_cast<float>(frame) / fps;
                const auto time = 1000 + frame * 1000 / fps;
                RUNNER_CHECK(track.Step({ 3.9f * seconds, 0, -5.2f * seconds }, time));
            }
            RUNNER_CHECK(Movement::Near(track.GetPosition(), { 39, 0, -52 }, .001f));
        }
    }

    /// Deliver 30 Hz traffic four frames at once. Only elapsed server time replenishes the budget.
    void Burst()
    {
        Movement track;
        track.Place({}, 0);
        for (unsigned step = 1; step <= 120; ++step)
        {
            const auto received = ((step + 3) / 4) * 134;
            RUNNER_CHECK(track.Step({ -.21f * step, 0, 0 }, received));
        }
        auto position = track.GetPosition();
        for (unsigned step = 0; step < 500; ++step)
            RUNNER_CHECK(!track.Step({ position[0] + 2.f, 0, 0 }, 4020));
        RUNNER_CHECK(track.GetPosition() == position);
    }

    /// Bursting, cutting a diagonal and backdating a packet cannot bypass the speed limit.
    void Overspeed()
    {
        Movement track;
        RUNNER_CHECK(!track.IsPlaced() && !track.Step({}, 100));
        track.Place({}, 100);
        RUNNER_CHECK(!track.Step({ 1.2f, 0, 1.2f }, 100));
        RUNNER_CHECK(track.Step({ 1.5f, 0, 0 }, 100));
        RUNNER_CHECK(!track.Step({ 1.6f, 0, 0 }, 100));
        RUNNER_CHECK(!track.Step({ 1.7f, 0, 0 }, 99));
        RUNNER_CHECK(!track.Step({ 1.8f, 0, 0 }, 134));
        RUNNER_CHECK(track.Step({ 1.7f, 0, 0 }, 134));
        RUNNER_CHECK(!track.Step({ 1.7f, 4, 0 }, 134));
        RUNNER_CHECK(track.Step({ 1.7f, -3, 0 }, 134));
        RUNNER_CHECK(!track.Step({ 2, -3, 0 }, 134));
        RUNNER_CHECK(!track.Step({ std::numeric_limits<float>::infinity(), 0, 0 }, 135));
        RUNNER_CHECK(!track.Step({ 0, std::numeric_limits<float>::quiet_NaN(), 0 }, 136));
        RUNNER_CHECK(Movement::Near(track.GetPosition(), { 1.7f, -3, 0 }, 0));
    }

    /// One long gap covers a legitimate step, then the normal budget applies immediately.
    void Silence()
    {
        Movement track;
        track.Place({}, 0);
        RUNNER_CHECK(track.Step({ 12, 0, 0 }, 1850));
        RUNNER_CHECK(!track.Step({ 15, 0, 0 }, 1850));
        RUNNER_CHECK(!track.Step({ 50, 0, 0 }, 100000));
        RUNNER_CHECK(!track.Step({ 16, 0, 0 }, 100000));
        RUNNER_CHECK(track.Step({ 13, 0, 0 }, 100000));
        track.Place({ 200, 18, -8 }, 100001);
        RUNNER_CHECK(!track.Step({ 13, 0, 0 }, 100002));
        RUNNER_CHECK(track.Step({ 199, 18, -8 }, 100002));
    }

    /// The server identifies the mission and both endpoints of the correction.
    void Corrections()
    {
        Buffer storage = {};
        auto message = Output(storage).first(28);
        RUNNER_CHECK(!Validate(Kind::Correction, message));
        message[1] = 1;
        RUNNER_CHECK(Validate(Kind::Correction, message));
        for (std::size_t bytes = 0; bytes <= 60; ++bytes)
            RUNNER_CHECK(Validate(Kind::Correction, Bytes(storage).first(bytes)) == (bytes == 28));
        for (std::size_t index = 4; index < 28; index += 4)
        {
            for (auto value : { -32768.f, 32768.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
            {
                Write(message, index, value);
                RUNNER_CHECK(!Validate(Kind::Correction, message));
            }
            Write(message, index, 0.f);
        }
        RUNNER_CHECK(PathFor(Kind::Correction) == foundry::network::Transport::TCP);
    }

    /// A fabricated waiting flag alone cannot release a gate. Both sides must still share the landing.
    void Landings()
    {
        using campaign::Volume;
        Player host;
        host.Ready = host.NextActive = host.Unit = 1;
        host.Waiting = 2;
        auto arrival = host;
        for (unsigned i = 0; i < 256; ++i)
        {
            arrival.Waiting = static_cast<std::uint8_t>(i);
            RUNNER_CHECK(Volume::Together(host, arrival) == (i == 2));
        }
        arrival = host;
        arrival.Feet = { 2.25f, .4f, 0.f };
        RUNNER_CHECK(Volume::Together(host, arrival));
        for (const auto property : { &Player::Down, &Player::Joining, &Player::NextActive, &Player::Ready, &Player::Unit, &Player::Level })
        {
            arrival.*property ^= 1;
            RUNNER_CHECK(!Volume::Together(host, arrival));
            arrival.*property ^= 1;
        }
        arrival.Feet[1] = 1.01f;
        RUNNER_CHECK(!Volume::Together(host, arrival));
        arrival.Feet = { 2.51f, 0.f, 0.f };
        RUNNER_CHECK(!Volume::Together(host, arrival));
        arrival.Feet[0] = std::numeric_limits<float>::quiet_NaN();
        RUNNER_CHECK(!Volume::Together(host, arrival));
    }

    const Suite Doors(BRUNNER_TEST_NAME, "gate-landings", Landings);          ///< Joining a player already at a gate.
    const Suite Pace(BRUNNER_TEST_NAME, "frame-rates", Rates);                ///< Valid movement under changing frame times.
    const Suite Jitter(BRUNNER_TEST_NAME, "network-bursts", Burst);           ///< Bunched samples.
    const Suite Limits(BRUNNER_TEST_NAME, "speed-limits", Overspeed);         ///< Rejected displacement.
    const Suite Delay(BRUNNER_TEST_NAME, "silence", Silence);                 ///< Finite catch-up window.
    const Suite Packets(BRUNNER_TEST_NAME, "correction-fields", Corrections); ///< Reliable correction format.
}
