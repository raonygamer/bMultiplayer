#include <multiplayer/campaign/PlayerTrack.hpp>

#include <foundry/game/Posture.hpp>
#include <runner/tests/Suite.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace
{
    using namespace multiplayer;
    using campaign::PlayerTrack;
    using runner::tests::Suite;

    /// @param time Elapsed time in the sender's straight-line walk.
    /// @return A four metre per second walk with the remote clock wrapping in the first second.
    Player Walking(unsigned time)
    {
        Player player;
        player.SampleTime = static_cast<std::uint16_t>(65000 + time);
        player.Playing = player.Ready = player.InMission = 1;
        player.Unit = 1;
        player.Load = 7;
        player.Feet = { .004f * std::min(time, 4000u), 0, 0 };
        player.View[3] = { player.Feet[0], 1.65f, 0 };
        player.Movement = { 1, 0, 0 };
        player.Speed = time < 4000 ? 4.f : 0.f;
        return player;
    }

    /// @param fps Guest render rate.
    /// @param delay Extra arrival delay of every second packet, in milliseconds.
    /// @param loss Whether the link also drops one in eleven samples.
    void Walk(unsigned fps, unsigned delay, bool loss)
    {
        PlayerTrack track;
        Player player;
        unsigned arrival = 0, previous = 0, packet = 0, idle = 0;
        float last = 0.f;
        for (unsigned tick = 0; tick <= 5 * fps; ++tick)
        {
            const auto now = tick * 1000 / fps;
            while (packet * 1000 / 30 + packet % 2 * delay <= now)
            {
                if (!loss || packet % 11 != 5)
                {
                    player = Walking(packet * 1000 / 30);
                    arrival = now;
                }
                ++packet;
            }
            track.Update(player, arrival, now, 7);
            const auto& frame = track.GetFrame();
            const auto x = frame.Feet[0];
            RUNNER_CHECK(x >= last && x <= player.Feet[0]);
            RUNNER_CHECK(std::abs(frame.View.Position[0] - x) < .0001f);
            if (now >= 400 && now < 4000)
            {
                const float speed = (x - last) * 1000.f / (now - previous);
                RUNNER_CHECK(speed <= (loss ? 5.f : 4.3f));
                if (!loss)
                    RUNNER_CHECK(speed >= 3.7f);
                idle = speed < .01f ? idle + now - previous : 0;
                RUNNER_CHECK(idle <= 40);
            }
            if (now > 4160)
                RUNNER_CHECK(x == 16.f);
            previous = now;
            last = x;
        }
        RUNNER_CHECK(!track.GetFrame().Speed);
    }

    /// Include two packets per render and frames arriving exactly on a tick boundary.
    void Cadence()
    {
        for (unsigned fps : { 15, 30, 60, 125 })
            Walk(fps, 0, false);
    }

    /// Alternate short and long gaps while the host advances at 30 Hz.
    void Jitter()
    {
        for (unsigned fps : { 30, 60, 125 })
            Walk(fps, 24, false);
    }

    /// A missing sample may briefly hold the visible body but must not launch it forward.
    void Loss()
    {
        for (unsigned fps : { 30, 60, 125 })
            Walk(fps, 24, true);
    }

    /// A lost sample followed by closely spaced deliveries must share catch-up.
    void Burst()
    {
        PlayerTrack track;
        unsigned arrival = 0;
        float last = 0.f;
        auto player = Walking(0);
        for (unsigned time = 0; time <= 400; ++time)
        {
            unsigned sent = 0;
            switch (time)
            {
            case 33:
            case 66:
            case 233:
            case 266:
            case 300:
                sent = time;
                break;
            case 210:
                sent = 133;
                break;
            case 214:
                sent = 166;
                break;
            case 219:
                sent = 200;
                break;
            }
            if (sent)
            {
                player = Walking(sent);
                arrival = time;
            }
            track.Update(player, arrival, time, 1);
            const auto x = track.GetFrame().Feet[0];
            RUNNER_CHECK(x >= last && x <= player.Feet[0]);
            RUNNER_CHECK(x - last <= .0065f);
            last = x;
        }
        RUNNER_CHECK(last == player.Feet[0]);
    }

    /// Once a brief burst ends, the extra delay must drain back to one sample.
    void Recovery()
    {
        PlayerTrack track;
        for (unsigned sent = 0; sent <= 3000; sent += 40)
        {
            const auto arrival = sent == 40 ? 64 : sent;
            track.Update(Walking(sent), arrival, arrival, 1);
            if (sent == 160)
                RUNNER_CHECK(track.GetFrame().Feet[0] < Walking(sent - 40).Feet[0]);
            if (sent >= 2400)
                RUNNER_CHECK(track.GetFrame().Feet == Walking(sent - 40).Feet);
        }
    }

    /// Reset the timeline across death, revival, a new life, a new unit and seat reuse.
    void Interruptions()
    {
        PlayerTrack track;
        track.Update(Walking(0), 10, 10, 4);
        track.Update(Walking(33), 43, 45, 4);
        RUNNER_CHECK(track.GetFrame().Feet[0] < Walking(33).Feet[0]);
        auto down = Walking(66);
        down.Down = 1;
        track.Update(down, 76, 76, 4);
        RUNNER_CHECK(track.GetFrame().Feet == down.Feet && !track.GetFrame().Speed);
        const auto alive = Walking(100);
        track.Update(alive, 110, 110, 4);
        RUNNER_CHECK(track.GetFrame().Feet == alive.Feet);
        auto next = Walking(133);
        next.Unit = 2;
        track.Update(next, 143, 143, 4);
        RUNNER_CHECK(track.GetFrame().Feet == next.Feet);
        next = Walking(166);
        next.Unit = 2;
        next.Load = 8;
        track.Update(next, 176, 176, 4);
        RUNNER_CHECK(track.GetFrame().Feet == next.Feet);
        next.Feet[2] = 1.f;
        track.Update(next, 176, 176, 5);
        RUNNER_CHECK(track.GetFrame().Feet == next.Feet);
        next.Level = 1;
        next.Feet[2] = .25f;
        next.SampleTime += 30;
        track.Update(next, 206, 206, 5);
        RUNNER_CHECK(track.GetFrame().Feet == next.Feet);
    }

    /// Reject stale gait, a pause longer than the clock modulus and short-range teleports.
    void Stalls()
    {
        PlayerTrack track;
        track.Update(Walking(0), 0, 0, 1);
        track.Update(Walking(34), 34, 34, 1);
        track.Update(Walking(34), 34, 250, 1);
        RUNNER_CHECK(track.GetFrame().Feet == Walking(34).Feet && !track.GetFrame().Speed);
        track.Update(Walking(68), 65604, 65604, 1);
        RUNNER_CHECK(track.GetFrame().Feet == Walking(68).Feet);
        auto jumped = Walking(102);
        jumped.Feet[2] = 2.f;
        track.Update(jumped, 65638, 65638, 1);
        RUNNER_CHECK(track.GetFrame().Feet == jumped.Feet);
        auto joined = Walking(136);
        joined.Joining = 1;
        track.Update(joined, 65672, 65672, 1);
        RUNNER_CHECK(track.GetFrame().Feet == joined.Feet && !track.GetFrame().Speed);
    }

    /// Both orders of a gate handoff preserve only the last shared life.
    void Crossing()
    {
        PlayerTrack track;
        auto pose = Walking(0);
        RUNNER_CHECK(!track.Crossing(pose, 9, 2));
        track.Update(pose, 100, 100, 9);
        RUNNER_CHECK(!track.Crossing(pose, 9, 1));
        RUNNER_CHECK(track.Crossing(pose, 9, 2));
        RUNNER_CHECK(!track.Crossing(pose, 9, 3));
        pose.Unit = 2;
        RUNNER_CHECK(track.Crossing(pose, 9, 1));
        RUNNER_CHECK(!track.Crossing(pose, 9, 3));
        RUNNER_CHECK(!track.Crossing(pose, 10, 1));
        pose.Joining = 1;
        RUNNER_CHECK(!track.Crossing(pose, 9, 1));
        pose.Joining = 0;
        ++pose.Level;
        RUNNER_CHECK(!track.Crossing(pose, 9, 1));
        --pose.Level;
        ++pose.Load;
        RUNNER_CHECK(!track.Crossing(pose, 9, 1));
        --pose.Load;
        pose.Feet[0] = 2;
        track.Update(pose, 150, 150, 9);
        RUNNER_CHECK(track.GetFrame().Feet == pose.Feet);
        RUNNER_CHECK(!track.Crossing(pose, 9, 1));
        RUNNER_CHECK(track.Crossing(pose, 9, 3));
    }

    /// The authority already has the actual body and must not render the previous network pose.
    void Local()
    {
        PlayerTrack track;
        for (unsigned i = 0; i < 100; ++i)
        {
            auto sample = Walking(i * 12);
            sample.Yaw = static_cast<float>(i);
            track.UpdateLocal(sample, i * 12, 5);
            const auto& frame = track.GetFrame();
            RUNNER_CHECK(frame.Feet == sample.Feet && frame.Yaw == sample.Yaw);
            RUNNER_CHECK(frame.View.Position == sample.View[3]);
        }
    }

    /// Both sides and diagonal offsets move the head without dragging either boot.
    void Balance()
    {
        constexpr auto count = black::WeaponBones::SoldierJoints;
        std::array<std::int32_t, count> map{};
        std::array<black::MuzzleTransform, count> rest{};
        for (unsigned i = 0; i < count; ++i)
        {
            map[i] = static_cast<std::int32_t>(count - 1 - i);
            rest[i] = { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 1, 0, 1 } };
        }
        for (unsigned i = 2; i <= 6; ++i)
            rest[map[i]].Position[1] = .82f + .12f * static_cast<float>(i - 2);
        rest[map[15]].Position[1] = 1.35f;
        rest[map[16]].Position[1] = 1.42f;
        for (unsigned i : { 17u, 21u })
        {
            const float x = i == 17 ? -.1f : .1f;
            rest[map[i]].Position = { x, .78f, 0, 1 };
            rest[map[i + 1]].Position = { x, .43f, .13f, 1 };
            rest[map[i + 2]].Position = { x, .09f, 0, 1 };
            rest[map[i + 3]].Position = { x, .04f, .2f, 1 };
        }
        const auto distance = [](const auto& a, const auto& b)
        {
            return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
        };
        for (const Vector shift : { Vector{ .42f, 0, 0 }, Vector{ -.42f, 0, 0 }, Vector{ .25f, 0, -.32f } })
        {
            auto pose = rest;
            RUNNER_CHECK(foundry::game::Posture::Follow(pose, map, shift));
            const auto& head = pose[map[16]];
            RUNNER_CHECK(std::abs(head.Position[0] - shift[0]) < .0001f);
            RUNNER_CHECK(std::abs(head.Position[2] - shift[2]) < .0001f);
            RUNNER_CHECK(head.Position[1] < 1.42f && head.Position[3] == 1.f && head.Up[3] == 0);
            float spine = distance(head.Position, pose[map[15]].Position) + distance(pose[map[15]].Position, pose[map[6]].Position);
            for (unsigned i = 2; i < 6; ++i)
                spine += distance(pose[map[i]].Position, pose[map[i + 1]].Position);
            RUNNER_CHECK(std::abs(spine - .6f) < .0001f && head.Up[1] > pose[map[6]].Up[1]);
            for (unsigned i : { 17u, 21u })
            {
                for (unsigned j = i; j < i + 2; ++j)
                {
                    const float before = distance(rest[map[j]].Position, rest[map[j + 1]].Position);
                    const float after = distance(pose[map[j]].Position, pose[map[j + 1]].Position);
                    RUNNER_CHECK(std::abs(before - after) < .0001f);
                }
                for (unsigned j = i + 2; j < i + 4; ++j)
                    RUNNER_CHECK(distance(pose[map[j]].Position, rest[map[j]].Position) < .0001f);
            }
        }

        auto pose = rest;
        RUNNER_CHECK(!foundry::game::Posture::Follow(pose, map, {}));
        RUNNER_CHECK(!foundry::game::Posture::Follow(pose, map, { 1, 0, 0 }));
        RUNNER_CHECK(!foundry::game::Posture::Follow(pose, map, { 0, 0, std::numeric_limits<float>::quiet_NaN() }));
        map[24] = map[6];
        RUNNER_CHECK(!foundry::game::Posture::Follow(pose, map, { .4f, 0, 0 }));
        for (unsigned i = 0; i < count; ++i)
            RUNNER_CHECK(pose[i].Position == rest[i].Position && pose[i].Up == rest[i].Up);
    }

    const Suite Balanced(BRUNNER_TEST_NAME, "posture", Balance);              ///< Third-person stance follows the authoritative eye.
    const Suite Timing(BRUNNER_TEST_NAME, "cadence", Cadence);                ///< Mixed host and client rates.
    const Suite Delay(BRUNNER_TEST_NAME, "jitter", Jitter);                   ///< Alternating packet arrivals.
    const Suite Dropped(BRUNNER_TEST_NAME, "loss", Loss);                     ///< Gaps without extrapolation.
    const Suite Bursts(BRUNNER_TEST_NAME, "bursts", Burst);                   ///< Bunched updates with missing packets.
    const Suite Recovered(BRUNNER_TEST_NAME, "recovery", Recovery);           ///< Gradual latency recovery.
    const Suite Lifetimes(BRUNNER_TEST_NAME, "interruptions", Interruptions); ///< Independent controller lifetimes.
    const Suite Gaps(BRUNNER_TEST_NAME, "stalls", Stalls);                    ///< Stale movement and discontinuous updates.
    const Suite Gates(BRUNNER_TEST_NAME, "gates", Crossing);                  ///< Retain a living partner across a shared gate.
    const Suite Immediate(BRUNNER_TEST_NAME, "server", Local);                ///< Local motion without network buffering.
}
