#include "network/Nodes.hpp"

#include <multiplayer/campaign/ArmPose.hpp>
#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Flight.hpp>
#include <multiplayer/campaign/Grip.hpp>
#include <multiplayer/campaign/Launch.hpp>
#include <multiplayer/campaign/LegTrack.hpp>
#include <multiplayer/campaign/Loadouts.hpp>
#include <multiplayer/campaign/Magazine.hpp>
#include <multiplayer/campaign/PlayerTrack.hpp>
#include <multiplayer/campaign/RegroupHold.hpp>
#include <multiplayer/campaign/Rescue.hpp>
#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/campaign/Shot.hpp>
#include <multiplayer/campaign/SpawnRate.hpp>
#include <multiplayer/campaign/Stage.hpp>
#include <multiplayer/campaign/Transfer.hpp>
#include <multiplayer/campaign/Volume.hpp>
#include <multiplayer/campaign/WaveSchedule.hpp>
#include <multiplayer/protocol/AreaSequence.hpp>
#include <multiplayer/protocol/Mission.hpp>
#include <multiplayer/session/Session.hpp>
#include <multiplayer/ui/Callsigns.hpp>
#include <multiplayer/ui/EndpointEntry.hpp>
#include <multiplayer/ui/Marker.hpp>
#include <runner/tests/Suite.hpp>

#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <limits>
#include <memory>
#include <thread>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::protocol;
    using session::Session;
    using namespace multiplayer::testing;

    /// @param condition Expected test result.
    /// @param line Location of the failed check.
    void Check(bool condition, int line)
    {
        if (!condition)
        {
            std::fprintf(stderr, "network check failed at line %d\n", line);
            throw runner::tests::Failure{};
        }
    }

#define REQUIRE(test) Check((test), __LINE__)

    /// Slot pressure must not silently shorten a scripted fight or block an unrelated wave.
    void TestWavePressure()
    {
        campaign::WaveSchedule waves;
        const auto scale = ServerRules::PopulationLimit;
        using Arrival = campaign::WaveSchedule::Arrival;
        const Arrival assault[] = { { { 1, 1 }, 0, true }, { { 2, 1 }, 0, false }, { { 3, 1 }, 15, true } };
        const Arrival ambient[] = { { { 4, 1 }, 0, false }, { { 4, 2 }, 0, false } };
        const Arrival adjacent[] = { { { 5, 1 }, 0, true }, { { 5, 2 }, 0, true } };
        REQUIRE(waves.Begin(assault, 10.f, scale));
        REQUIRE(waves.Begin(ambient, 10.f, scale));
        REQUIRE(waves.Begin(adjacent, 10.f, scale));
        auto* active = waves.Find({ 1, 1 });
        auto* waiting = waves.Find({ 2, 1 });
        auto* delayed = waves.Find({ 3, 1 });
        auto* patrol = waves.Find({ 4, 1 });
        auto* other = waves.Find({ 5, 1 });
        REQUIRE(active && waiting && delayed && patrol && other);
        active->Soldier = { 6, 1 };
        waves.Advance(10.f);
        for (unsigned tick = 11; tick <= 46; ++tick)
        {
            const auto now = static_cast<float>(tick);
            for (auto* point : { waiting, delayed, patrol, other })
                if (waves.Due(*point, now))
                    waves.Retry(*point, now);
            REQUIRE(waves.Due(*waiting, now));
            REQUIRE(waves.Due(*delayed, now) == (tick >= 25));
            if (tick <= 15)
                REQUIRE(patrol->Cleared == (tick == 15));
            if (tick <= 30)
                REQUIRE(other->Cleared == (tick == 30));
            waves.Advance(now);
        }
        active->Cleared = true;
        waiting->Soldier = { 7, 1 };
        waves.Advance(47.f);
        waiting->Cleared = true;
        waves.Advance(48.f);
        waves.Retry(*delayed, 66.f);
        REQUIRE(!delayed->Cleared);
        waves.Retry(*delayed, 67.f);
        REQUIRE(delayed->Cleared);
        waves.Advance(67.f);
        REQUIRE(!waves.Due(*active, 69.f) && waves.Due(*active, 69.5f));
        REQUIRE(!waves.Due(*delayed, 84.f) && waves.Due(*delayed, 84.5f));
    }

    /// A blocked soldier can only borrow a completed entrance within this pass of its own scripted attack.
    void TestWaveEntrances()
    {
        campaign::WaveSchedule waves;
        constexpr auto Triple = ServerRules::PopulationLimit;
        using Arrival = campaign::WaveSchedule::Arrival;
        const Arrival assault[] = { { { 1, 1 }, 0, true }, { { 2, 1 }, 5, false } };
        const Arrival second[] = { { { 3, 1 }, 0, true }, { { 3, 2 }, 0, true } };
        const Arrival adjacent[] = { { { 4, 1 }, 0, true }, { { 4, 2 }, 0, true } };
        const Arrival guards[] = { { { 5, 1 }, 0, false }, { { 6, 1 }, 0, false } };
        REQUIRE(waves.Begin(assault, 0.f, Triple));
        REQUIRE(waves.Begin(second, .05f, Triple));
        REQUIRE(waves.Begin(adjacent, 0.f, Triple));
        REQUIRE(waves.Begin(guards, 0.f, Triple));
        auto* opening = waves.Find({ 1, 1 });
        auto* waiting = waves.Find({ 2, 1 });
        auto* other = waves.Find({ 3, 1 });
        auto* far = waves.Find({ 4, 1 });
        auto* patrol = waves.Find({ 5, 1 });
        auto* guard = waves.Find({ 6, 1 });
        REQUIRE(opening && waiting && other && far && patrol && guard);
        REQUIRE(!waves.CanReuse(*waiting, *opening, 8.f));
        opening->Cleared = true;
        REQUIRE(!waves.CanReuse(*waiting, *opening, 8.f));
        opening->Cleared = false;
        opening->Soldier = { 9, 3 };
        REQUIRE(!waves.CanReuse(*waiting, *opening, 8.f));
        opening->Cleared = true;
        REQUIRE(!waves.CanReuse(*waiting, *opening, 7.49f));
        REQUIRE(waves.CanReuse(*waiting, *opening, 7.5f));
        for (auto* unrelated : { other, far, patrol })
        {
            unrelated->Soldier = { 9, 4 };
            unrelated->Cleared = true;
            REQUIRE(!waves.CanReuse(*waiting, *unrelated, 8.f));
        }
        REQUIRE(!waves.CanReuse(*guard, *patrol, 8.f));
        waiting->Soldier = { 9, 5 };
        REQUIRE(!waves.CanReuse(*waiting, *opening, 8.f));
        waiting->Cleared = true;
        waves.Advance(8.f);
        REQUIRE(!waves.CanReuse(*waiting, *opening, 20.f));
        waves.Release(*waiting);
        REQUIRE(!waves.CanReuse(*waiting, *opening, 21.f));
    }

    /// Staggered arrivals share a wave, even when the opening group has already died.
    void TestWaves()
    {
        campaign::WaveSchedule waves;
        const auto triple = ServerRules::PopulationLimit;
        using Arrival = campaign::WaveSchedule::Arrival;
        const Arrival attack[] = { { { 1, 1 }, 0, false }, { { 2, 1 }, 15, true } };
        const Arrival concurrent[] = { { { 3, 1 }, 0, true }, { { 4, 1 }, 0, true } };
        const Arrival repeated[] = { attack[0], attack[0] };
        REQUIRE(!waves.Begin(repeated, 10.f, triple));
        REQUIRE(!waves.Begin(std::span(attack).first(1), 10.f, triple));
        REQUIRE(!waves.Begin(attack, 10.f, ServerRules::Unit));
        REQUIRE(waves.Empty());
        REQUIRE(waves.Begin(attack, 10.f, triple));
        REQUIRE(waves.Begin(concurrent, 10.f, triple));
        auto* front = waves.Find({ 1, 1 });
        auto* rear = waves.Find({ 2, 1 });
        auto* adjacent = waves.Find({ 3, 1 });
        REQUIRE(front && rear && adjacent && front->Batch == rear->Batch && front->Batch != adjacent->Batch);
        REQUIRE(waves.Due(*front, 10.f) && !waves.Due(*rear, 24.9f));
        front->Soldier = { 9, 9 };
        REQUIRE(waves.Required(front->Soldier) && !waves.Required({}) && !waves.Required({ 7, 3 }));
        REQUIRE(!waves.Due(*front, 11.f));
        front->Cleared = true;
        REQUIRE(!waves.Required(front->Soldier));
        waves.Advance(20.f);
        REQUIRE(waves.Hold(*front, 25.f) && !waves.Due(*front, 25.f) && waves.Due(*rear, 25.f));
        rear->Cleared = true;
        waves.Advance(26.f);
        REQUIRE(!waves.Due(*front, 28.f) && waves.Due(*front, 29.f));
        REQUIRE(!waves.Due(*rear, 43.f) && waves.Due(*rear, 44.f));
        REQUIRE(!waves.Begin(attack, 45.f, triple));
        REQUIRE(waves.Find({ 1, 1 }) == front);
        front->Cleared = rear->Cleared = true;
        waves.Advance(46.f);
        REQUIRE(waves.Hold(*rear, 47.f) && !waves.Hold(*rear, 49.f) && !waves.Skip(*front));
        REQUIRE(waves.Hold(*adjacent, 49.f));
        waves.Retry(*adjacent, 29.f);
        REQUIRE(!adjacent->Cleared);
        waves.Retry(*adjacent, 30.f);
        REQUIRE(adjacent->Cleared);
        waves.Release(*front);
        waves.Release(*rear);
        waves.Release(*adjacent);
        waves.Release(*waves.Find({ 4, 1 }));
        REQUIRE(waves.Empty());

        const Arrival patrol[] = { { { 1, 2 }, 0, false }, { { 2, 2 }, 2, false } };
        for (unsigned i = 0; i < 8; ++i)
        {
            const float time = 50.f + static_cast<float>(i);
            REQUIRE(!waves.Begin(std::span(patrol).first(1), time, 2));
            REQUIRE(waves.Begin(patrol, time, 2));
            REQUIRE(waves.Begin(attack, time, 2));
            for (const auto& arrival : patrol)
            {
                auto* point = waves.Find(arrival.Source);
                REQUIRE(point && waves.Skip(*point) == (i % 2 != 0));
                waves.Release(*point);
            }
            for (const auto& arrival : attack)
            {
                auto* point = waves.Find(arrival.Source);
                REQUIRE(point && !waves.Skip(*point));
                waves.Release(*point);
            }
        }

        // No partial reservations or credit changes with one remaining slot.
        std::array<Arrival, campaign::WaveSchedule::Limit - 1> full{};
        for (unsigned i = 0; i < full.size(); ++i)
            full[i].Source = { i + 1, 5 };
        REQUIRE(waves.Begin(full, 61.f, triple));
        REQUIRE(!waves.Begin(attack, 61.f, triple));
        REQUIRE(!waves.Find(attack[0].Source) && !waves.Find(attack[1].Source));
        waves.Release(waves.Entries().front());
        REQUIRE(waves.Begin(attack, 61.f, triple));
        waves.Reset();
        REQUIRE(waves.Empty());
        for (int i = 0; i < 2; ++i)
        {
            REQUIRE(waves.Begin(patrol, 0.f, 2));
            auto* member = waves.Find(patrol[0].Source);
            REQUIRE(member && !waves.Skip(*member));
            member->Soldier = { 2, 4 };
            REQUIRE(!waves.Required(member->Soldier));
            for (const auto& arrival : patrol)
                waves.Release(*waves.Find(arrival.Source));
            waves.Reset();
        }
    }

    /// A nonintegral ratio of render and network rates must not round every update up to another frame.
    void TestCadence()
    {
        for (const unsigned fps : { 15, 29, 30, 31, 40, 45, 50, 59, 60, 72, 90, 120, 144, 165, 240, 1000 })
        {
            auto host = std::make_unique<Node>(Image);
            REQUIRE(host->Campaign.Start(Role::Host, Loopback, 0, "Timing"));
            unsigned updates = 0;
            for (unsigned frame = 0; frame < 10 * fps; ++frame)
            {
                const auto now = 1000 + frame * 1000 / fps;
                updates += host->Campaign.IsSampleDue(now);
                Tick(*host, now, {});
                REQUIRE(!host->Campaign.IsSampleDue(now));
            }
            const auto expected = 10 * std::min(fps, 30u);
            REQUIRE(updates + 1 >= expected && updates <= expected + 1);
            REQUIRE(host->Campaign.IsSampleDue(15000));
            Tick(*host, 15000, {});
            REQUIRE(!host->Campaign.IsSampleDue(15010));
            REQUIRE(host->Campaign.IsSampleDue(15033));
        }
    }

    /// Keep the aim on the short arc through north and never sweep a stale body through a level.
    void TestPlayerTrack()
    {
        Player sample;
        sample.Playing = 1;
        sample.Yaw = 179.f;
        sample.Movement = { 1, 0, 0 };
        sample.Speed = 4.5f;
        campaign::PlayerTrack track;
        sample.SampleTime = 100;
        track.Update(sample, 100, 100, 5);
        sample.Yaw = -179.f;
        sample.Feet[0] = .18f;
        sample.SampleTime = 140;
        track.Update(sample, 140, 160, 5);
        const auto& frame = track.GetFrame();
        REQUIRE(std::abs(frame.Feet[0] - .09f) < .0001f && std::abs(frame.Yaw) == 180.f);
        REQUIRE(frame.Speed == 4.5f && frame.GaitSpeed() == 2.8f);
        sample.Feet[0] = 10;
        sample.Movement = { 0, 0, -1 };
        sample.SampleTime = 180;
        track.Update(sample, 180, 180, 5);
        REQUIRE(frame.Feet[0] == 10.f && frame.GaitSpeed() == 4.5f);
        sample.Feet[0] = 11.f;
        sample.SampleTime = 210;
        track.Update(sample, 210, 210, 6);
        REQUIRE(frame.Feet[0] == 11.f);
        sample.Feet[2] = .018f;
        sample.Speed = .56f;
        sample.Movement = { 0, 0, 1 };
        sample.SampleTime = 242;
        track.Update(sample, 242, 242, 6);
        track.Update(sample, 242, 274, 6);
        REQUIRE(frame.Feet[2] == .018f && frame.Speed < 4.f && frame.Direction[2] < 0.f);
        track.Update(sample, 242, 274, 6);
        REQUIRE(frame.Direction[2] < 0.f);
        sample.Speed = 0.f;
        sample.SampleTime = 275;
        track.Update(sample, 275, 315, 6);
        track.Update(sample, 275, 354, 6);
        REQUIRE(frame.Speed == 0.f);
        sample.Speed = 4.5f;
        sample.SampleTime = 355;
        track.Update(sample, 355, 390, 6);
        REQUIRE(frame.Direction[2] > 0.f && frame.Speed > 0.f);
        track.Update(sample, 355, 520, 6);
        REQUIRE(frame.Speed == 0.f);
    }

    /// Reordered, duplicate and batched arm packets must not yank the wrist forward.
    void TestArmContinuity()
    {
        Player player{};
        player.Weapon = 5;
        campaign::ArmPose pose;
        campaign::ArmSample sample;
        campaign::ArmTrack track;
        REQUIRE(sample.Encode(player, pose, 120) && track.Push(player, sample, 10));
        pose.Gun.Position[0] = .16f;
        REQUIRE(sample.Encode(player, pose, 152) && track.Push(player, sample, 42));
        REQUIRE(!track.Push(player, sample, 43));
        REQUIRE(sample.Encode(player, pose, 148) && !track.Push(player, sample, 44));
        REQUIRE(sample.Encode(player, pose, 184) && track.Push(player, sample, 50));
        REQUIRE(track.Read(50, pose) && std::abs(pose.Gun.Position[0] - .04f) < .001f);
        REQUIRE(track.Read(82, pose) && std::abs(pose.Gun.Position[0] - .16f) < .001f);
        REQUIRE(!track.Read(251, pose));
        REQUIRE(sample.Encode(player, pose, 1) && track.Push(player, sample, 252));
        REQUIRE(track.Read(252, pose) && std::abs(pose.Gun.Position[0] - .16f) < .001f);
    }

    /// Exercise packet rejection, wrapping timestamps and expiry of the interpolated arms.
    void TestArmPose()
    {
        Player player{};
        player.Weapon = 5;
        campaign::ArmPose pose;
        campaign::ArmSample sample;
        campaign::ArmTrack track;
        pose.Gun.Position = { -.09f, -.22f, .12f };
        pose.Support.Position = { .09f, -.06f, .42f };
        REQUIRE(sample.Encode(player, pose, 65520));
        REQUIRE(track.Push(player, sample, 10));
        pose.Aiming = true;
        pose.Gun.Position[0] = .09f;
        pose.Trigger = campaign::Joint::View(-90.f, 0.f);
        pose.Magazine.Position = { .05f, -.14f, .22f };
        pose.Released = 1.f;
        player.Stance = Player::Reloading;
        pose.Support.Forward = { 1.f, 0.f, 0.f };
        REQUIRE(sample.Encode(player, pose, 65554));
        REQUIRE(track.Push(player, sample, 44));
        REQUIRE(track.Read(61, pose) && pose.Aiming && std::abs(pose.Gun.Position[0]) < .0001f);
        REQUIRE(std::abs(pose.Support.Forward[0] - .7071f) < .0001f);
        REQUIRE(std::abs(pose.Trigger.Forward[0] + .7071f) < .0001f);
        REQUIRE(std::abs(pose.Gun.Forward[0]) < .0001f);
        REQUIRE(std::abs(pose.Magazine.Position[1] + .07f) < .0001f);
        REQUIRE(pose.Action == Player::Reloading && pose.Released > 0 && pose.Released < 1);
        REQUIRE(track.Read(80, pose) && std::abs(pose.Gun.Position[0] - .09f) < .0001f);
        REQUIRE(std::abs(pose.Magazine.Position[2] - .22f) < .0001f);
        auto invalid = sample;
        invalid.Clock = { 0, 32 };
        REQUIRE(!track.Push(player, invalid, 81));
        invalid.Clock = { 65535, 0 };
        REQUIRE(!track.Push(player, invalid, 81));
        invalid = sample;
        invalid.Trigger.Up = invalid.Trigger.Forward;
        REQUIRE(!track.Push(player, invalid, 82));
        invalid = sample;
        invalid.Magazine.Basis.Up = invalid.Magazine.Basis.Forward;
        REQUIRE(!track.Push(player, invalid, 82));
        invalid = sample;
        invalid.Flags |= 0x80;
        REQUIRE(!track.Push(player, invalid, 84));
        ++player.Load;
        REQUIRE(!track.Push(player, sample, 90));
        --player.Load;
        sample.Gun.Basis.Forward = sample.Gun.Basis.Up;
        REQUIRE(!track.Push(player, sample, 96));
        REQUIRE(!track.Read(245, pose));
        pose.Magazine.Position[1] = -1.24f;
        REQUIRE(sample.Encode(player, pose, 65588));
        REQUIRE(track.Push(player, sample, 246));
        REQUIRE(track.Read(263, pose) && std::abs(pose.Magazine.Position[1] + 1.24f) < .0001f);
        pose.Gun.Up[0] = std::numeric_limits<float>::quiet_NaN();
        REQUIRE(!sample.Encode(player, pose, 65596));
    }

    /// Only a bounded translation and rotation about the accepted shot direction can change the view.
    void TestServerEye()
    {
        using campaign::Joint;
        const auto base = Joint::Sight(42.f, -10.f, { 2.f, 3.f, 4.f });
        auto eye = base;
        Joint frame{ base[1], {}, base[2], { 2.38f, 2.95f, 4.f } };
        for (unsigned i = 0; i < 3; ++i)
            frame.Up[i] = -base[0][i];
        REQUIRE(frame.Adjust(eye) && eye[0] == base[1] && eye[2] == base[2] && eye[3] == frame.Position);
        const auto valid = eye;
        for (unsigned i = 0; i < 3; ++i)
        {
            auto invalid = frame;
            invalid.Position[i] = std::numeric_limits<float>::quiet_NaN();
            REQUIRE(!invalid.Adjust(eye) && eye == valid);
            invalid = frame;
            invalid.Up[i] = std::numeric_limits<float>::infinity();
            REQUIRE(!invalid.Adjust(eye) && eye == valid);
        }
        auto invalid = frame;
        invalid.Position[0] += 1.01f;
        REQUIRE(!invalid.Adjust(eye) && eye == valid);
        invalid = frame;
        std::swap(invalid.Up, invalid.Right);
        REQUIRE(!invalid.Adjust(eye) && eye == valid);
        invalid = frame;
        invalid.Forward[1] += .001f;
        REQUIRE(!invalid.Adjust(eye) && eye == valid);
        invalid = frame;
        invalid.Up = invalid.Right;
        REQUIRE(!invalid.Adjust(eye) && eye == valid);
    }

    /// The eye and the wrist reach a short recoil peak together, even if the next aim is already known.
    void TestRecoilPlayback()
    {
        using campaign::Joint;
        Player player{};
        player.Weapon = 5;
        campaign::ArmPose sent;
        campaign::ArmSample sample;
        campaign::ArmTrack track;
        REQUIRE(sample.Encode(player, sent, 0) && track.Push(player, sample, 120));
        sent.View = Joint::View(0, 1.5f);
        sent.Gun = Joint::View(0, 5.2f);
        REQUIRE(sample.Encode(player, sent, 32) && track.Push(player, sample, 152));
        campaign::ArmPose pose;
        const auto tilt = [&pose]()
        {
            return pose.View.Rotate(pose.Gun.Forward)[1];
        };
        const auto ahead = Joint::View(0, .5f);
        REQUIRE(track.Present(152, ahead, pose) && std::abs(tilt()) < .0001f);
        REQUIRE(track.Present(168, ahead, pose) && std::abs(tilt() - Joint::View(0, 3.35f).Forward[1]) < .0001f);
        REQUIRE(track.Present(184, ahead, pose) && std::abs(tilt() - Joint::View(0, 6.7f).Forward[1]) < .0001f);
        const auto turn = Joint::View(90, 0);
        REQUIRE(track.Present(184, turn, pose) && pose.View.Forward == turn.Forward);
        REQUIRE(track.Present(262, ahead, pose) && std::abs(tilt() - Joint::View(0, 6.2f).Forward[1]) < .0001f);
        REQUIRE(track.Present(312, ahead, pose) && pose.View.Forward == ahead.Forward);
        REQUIRE(!track.Present(353, ahead, pose));
        sent.View.Forward = sent.View.Up;
        REQUIRE(!sample.Encode(player, sent, 64));
    }

    /// A 20 Hz sender and a 30 Hz display alternate two presentation ticks with one.
    /// Both the muzzle rise and the dip must survive the early recovery packet.
    void TestRecoilExtrema()
    {
        using campaign::Joint;
        Player player = {};
        player.Weapon = 5;
        player.Stance = Player::Firing;
        const auto sample = [&](campaign::ArmTrack& track, std::uint64_t sent, std::uint64_t received, float pitch)
        {
            campaign::ArmPose pose;
            pose.View = Joint::View(0, pitch * .2f);
            pose.Gun = Joint::View(0, pitch * .8f);
            pose.Support.Position[1] = pitch * .01f;
            campaign::ArmSample packet;
            REQUIRE(packet.Encode(player, pose, sent));
            REQUIRE(track.Push(player, packet, received));
        };
        const auto check = [](const campaign::ArmTrack& track, std::uint64_t now, float pitch)
        {
            campaign::ArmPose pose;
            REQUIRE(track.Present(now, {}, pose));
            REQUIRE(std::abs(pose.View.Rotate(pose.Gun.Forward)[1] - Joint::View(0, pitch).Forward[1]) < .0002f);
            REQUIRE(std::abs(pose.Support.Position[1] - pitch * .01f) < .0002f);
        };
        for (const auto sign : { -1.f, 1.f })
        {
            campaign::ArmTrack track;
            sample(track, 0, 100, 0);
            sample(track, 50, 167, sign * 7);
            sample(track, 100, 200, sign * 5);
            check(track, 200, sign * 7);
            check(track, 250, sign * 5);
        }

        // A continuation should keep blending. A network burst arriving on
        // the same display tick must not force an instantaneous full kick.
        campaign::ArmTrack rising;
        sample(rising, 0, 100, 0);
        sample(rising, 50, 167, 4);
        sample(rising, 100, 200, 7);
        check(rising, 200, 4 * .66f);
        campaign::ArmTrack burst;
        sample(burst, 0, 100, 0);
        sample(burst, 50, 167, 7);
        sample(burst, 100, 167, 0);
        check(burst, 167, 0);
    }

    /// A change of direction cannot exchange the two planted feet in one draw.
    void TestFootwork()
    {
        using Pose = campaign::LegTrack::Pose;
        const auto length = [](const campaign::Joint& first, const campaign::Joint& second)
        {
            const auto& a = first.Position;
            const auto& b = second.Position;
            return std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
        };
        Pose step;
        step.Hip.Position = { .1f, .8f, 0.f };
        step.Knee.Position = { .1f, .57f, .33f };
        step.Ankle.Position = { .1f, .16f, .4f };
        step.Toe.Position = { .1f, .07f, .52f };
        campaign::LegTrack track;
        REQUIRE(!track.Follow(step, 1.f, 1.3f));
        Pose stop = step;
        stop.Knee.Position = { .1f, .4f, .05f };
        stop.Ankle.Position = { .1f, .19f, -.31f };
        stop.Toe.Position = { .1f, .1f, -.19f };
        auto current = stop;
        REQUIRE(track.Follow(current, 1.033f, .5f));
        REQUIRE(current.Hip.Position == stop.Hip.Position);
        REQUIRE(length(current.Ankle, step.Ankle) < .14f);
        REQUIRE(std::abs(length(current.Hip, current.Knee) - length(stop.Hip, stop.Knee)) < .0001f);
        REQUIRE(std::abs(length(current.Knee, current.Ankle) - length(stop.Knee, stop.Ankle)) < .0001f);
        REQUIRE(std::abs(length(current.Ankle, current.Toe) - length(stop.Ankle, stop.Toe)) < .0001f);
        auto paused = stop;
        REQUIRE(track.Follow(paused, 1.033f, .5f) && paused.Ankle.Position == current.Ankle.Position);
        for (int tick = 2; tick <= 8; ++tick)
        {
            auto next = stop;
            track.Follow(next, 1.f + .033f * static_cast<float>(tick), 0.f);
            REQUIRE(length(current.Ankle, next.Ankle) < .13f);
            current = next;
        }
        REQUIRE(current.Ankle.Position == stop.Ankle.Position);
        REQUIRE(!track.Follow(step, 2.f, 0.f));

        // A planted boot can also twist without translating its ankle.
        auto pivot = step;
        pivot.Ankle = pivot.Toe = campaign::Joint::View(90.f, 0.f);
        pivot.Ankle.Position = step.Ankle.Position;
        pivot.Toe.Position = { .22f, .07f, .4f };
        REQUIRE(track.Follow(pivot, 2.033f, 0.f));
        REQUIRE(length(pivot.Ankle, step.Ankle) < .0001f);
        REQUIRE(pivot.Ankle.Forward[0] > 0.f && pivot.Ankle.Forward[0] < .36f);
        REQUIRE(std::abs(length(pivot.Ankle, pivot.Toe) - length(step.Ankle, step.Toe)) < .0001f);
        REQUIRE(!track.Follow(step, .1f, 0.f));
    }

    /// The rifle skeleton releases its fore-end to support a sidearm. Keep the
    /// original segment lengths and let the hand move away for other actions.
    void TestGrip()
    {
        campaign::SupportPath path;
        const Vector start{ 0, 1, 0 }, target{ 0, 1, .48f };
        REQUIRE(path.Follow(start, false, 200) == start);
        const auto retreat = path.Follow(target, true, 233);
        REQUIRE(retreat[2] > .1f && retreat[2] < .11f);
        REQUIRE(path.Follow(target, true, 233) == retreat);
        const auto returning = path.Follow(target, false, 266);
        REQUIRE(returning[2] > .2f && returning[2] < .22f);
        REQUIRE(path.Follow(start, false, 600) == start);
        REQUIRE(path.Follow(target, false, 611) == target);

        constexpr Vector Shoulder{ .225f, .070f, -.199f };
        constexpr Vector Elbow{ .244f, -.137f, .055f };
        constexpr Vector Wrist{ .100f, -.044f, .242f };
        constexpr Vector Firing{ -.024f, -.096f, -.069f };
        constexpr Vector Right{ 1, 0, 0 }, Up{ 0, 1, 0 }, Forward{ 0, 0, 1 };
        const auto difference = [](Vector a, Vector b)
        {
            return Vector{ a[0] - b[0], a[1] - b[1], a[2] - b[2] };
        };
        const auto length = [](Vector v)
        {
            return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        };

        campaign::Grip grip;
        REQUIRE(grip.Solve(Shoulder, Elbow, Wrist, Firing, Right, Up, Forward));
        REQUIRE(length(difference(grip.Wrist, Firing)) < .12f && grip.Wrist[2] < 0);
        REQUIRE(grip.Elbow[1] < grip.Wrist[1]);
        const auto upper = difference(Elbow, Shoulder);
        const auto lower = difference(Wrist, Elbow);
        REQUIRE(std::abs(length(upper) - length(difference(grip.Elbow, Shoulder))) < .00001f);
        REQUIRE(std::abs(length(lower) - length(difference(grip.Wrist, grip.Elbow))) < .00001f);
        REQUIRE(length(difference(grip.Upper.Apply(upper), difference(grip.Elbow, Shoulder))) < .00001f);
        REQUIRE(length(difference(grip.Lower.Apply(lower), difference(grip.Wrist, grip.Elbow))) < .00001f);
        REQUIRE(std::abs(length(grip.Hand.Apply(Up)) - 1.f) < .00001f);
        REQUIRE(grip.Solve(Shoulder, Elbow, { .083f, -.259f, .254f }, Firing, Right, Up, Forward));
        REQUIRE(grip.Wrist[1] < Firing[1] - .10f && std::abs(grip.Wrist[2] - Firing[2]) < .03f);
        REQUIRE(!grip.Solve(Shoulder, Elbow, { .1f, -.5f, 0 }, Firing, Right, Up, Forward));
        REQUIRE(!grip.Solve(Shoulder, Shoulder, Wrist, Firing, Right, Up, Forward));
        REQUIRE(!grip.Solve({}, {}, {}, {}, {}, {}, {}));
    }

    /// Controller and text input share a draft. Only confirmation may change a stored endpoint.
    void TestEntry()
    {
        using Field = ui::EndpointEntry::Field;
        std::string address = "192.168.1.1";
        std::string port = "45410";
        {
            ui::EndpointEntry edit(Field::Address, address);
            REQUIRE(edit.Anchor() == 0 && edit.Cursor() == address.size());
            REQUIRE(edit.Insert(U"10.1.2.3:65636"));
            REQUIRE(!edit.Apply(address, port));
        }
        REQUIRE(address == "192.168.1.1" && port == "45410");
        ui::EndpointEntry host(Field::Address, address);
        REQUIRE(host.Insert(U"127.0.0.2"));
        host.Erase(false);
        REQUIRE(host.Insert(U"1"));
        REQUIRE(host.Apply(address, port));
        REQUIRE(address == "127.0.0.1" && port == "45410");
        host.Place(4);
        host.Move(true, true);
        REQUIRE(host.Insert(U"255"));
        REQUIRE(host.Text() == "127.255.0.1" && host.Cursor() == 7 && host.Anchor() == 7);
        host.Erase(true);
        REQUIRE(host.Text() == "127.2550.1" && !host.Apply(address, port));
        host.SelectAll();
        REQUIRE(host.Insert(U"010.002.010.099:00300"));
        REQUIRE(host.Apply(address, port));
        REQUIRE(address == "10.2.10.99" && port == "300");
        for (const auto text : { U"0.0.0.0", U"127.0.0.256", U"1..2.3", U"192.168.1", U"224.0.0.1", U"1.2.3.4:", U"1.2.3.4:0", U"1.2.3.4:9:9" })
        {
            host.SelectAll();
            REQUIRE(host.Insert(text) && !host.Apply(address, port));
            REQUIRE(address == "10.2.10.99" && port == "300");
        }
        ui::EndpointEntry number(Field::Port, port);
        REQUIRE(!number.Insert(U"bad") && !number.Insert(U"123456") && number.Text() == port);
        REQUIRE(number.Insert(U"8080"));
        number.Move(false);
        number.Erase(true);
        REQUIRE(number.Insert(U"1") && number.Apply(port, port));
        REQUIRE(port == "8081");
        number.SelectAll();
        REQUIRE(number.Insert(U"65535") && number.Apply(port, port) && port == "65535");
        std::string name = "PLAYER";
        ui::EndpointEntry callsign(Field::Name, name);
        REQUIRE(!callsign.Insert(U"BRAVO [1]") && callsign.Text() == name);
        REQUIRE(callsign.Insert(U"  bravo two   ") && callsign.Apply(name, port));
        REQUIRE(name == "BRAVO TWO" && port == "65535");
        callsign.SelectAll();
        callsign.Erase(false);
        REQUIRE(!callsign.Apply(name, port) && name == "BRAVO TWO");
    }

    /// Seven names on one edge must fit between the corner gauge and the control legend.
    void TestMarkers()
    {
        REQUIRE(ui::Marker::Range({}, { 0, 0, 9.9f }, false) == 0);
        REQUIRE(ui::Marker::Range({}, { 0, 0, 10.f }, false) == 10);
        REQUIRE(ui::Marker::Range({ 1.f, 0, 2.f }, { 4.f, 0, 6.f }, true) == 5);
        REQUIRE(ui::Marker::Range({}, { 0, .1f, 0 }, true) == 1);
        REQUIRE(ui::Marker::Range({}, { 0, 0, 20000.f }, false) == 9999);
        std::array<ui::Marker, Capacity - 1> group = {};
        for (std::uint8_t slot = 0; slot < group.size(); ++slot)
            group[slot] = { 70, 240, 45, -1, slot, false };
        ui::Marker::Arrange(group, 854, 480);
        REQUIRE(group.front().Y >= 105 && group.back().Y <= 260);
        for (std::size_t i = 1; i < group.size(); ++i)
        {
            REQUIRE(group[i].Slot == i);
            REQUIRE(group[i].Y - group[i - 1].Y >= 14);
        }
        group[0] = { 70, 20, 45, -1, 0, false };
        group[1] = { 784, 20, 45, 1, 1, false };
        group[2] = { 430, 200, 45, 0, 2, true };
        ui::Marker::Arrange(std::span(group).first(3), 854, 480);
        REQUIRE(group[0].Y == group[1].Y && group[0].Y >= 105);
        REQUIRE(group[2].X == 430 && group[2].Y == 200);

        constexpr ui::TextBounds Talker{ 34, 100, 235, 132 };
        for (std::uint8_t slot = 0; slot < group.size(); ++slot)
            group[slot] = { 75, 103, 52, -1, slot, false };
        ui::Marker::Arrange(group, 854, 480, {}, Talker);
        REQUIRE(group.front().Y > Talker.Bottom + 6);
        REQUIRE(group.back().Y <= 260);
        for (std::size_t i = 1; i < group.size(); ++i)
            REQUIRE(group[i].Y - group[i - 1].Y >= 14);

        constexpr ui::TextBounds Objective{ 240, 107, 610, 147 };
        for (std::uint8_t slot = 0; slot < group.size(); ++slot)
            group[slot] = { 426, 119, 60, 0, slot, (slot & 1) != 0 };
        ui::Marker::Arrange(group, 854, 480, Objective);
        for (std::size_t i = 0; i < group.size(); ++i)
        {
            const auto& mark = group[i];
            REQUIRE(mark.Y - 5 > Objective.Bottom || mark.Y + (mark.Down ? 14 : 11) < Objective.Top);
            REQUIRE(mark.Y > 38 && mark.Y < 399);
            if (i)
                REQUIRE(mark.Y - group[i - 1].Y >= (group[i - 1].Down ? 23 : 20));
        }
        group[0] = { 70, 119, 45, -1, 0, false };
        group[1] = { 426, 119, 60, 0, 1, false };
        ui::Marker::Arrange(std::span(group).first(2), 854, 480, Objective);
        REQUIRE(group[0].Y == 119 && group[1].Y + 11 < Objective.Top);
    }

    /// A brain can be reused or allocated in a different order across clients.
    void TestLoadouts()
    {
        using campaign::Loadouts;
        Player host;
        host.Ready = 1;
        host.Level = 2;
        host.Unit = 1;
        host.Load = 9;
        Loadouts gear;
        gear.Level = host.Level;
        gear.Unit = host.Unit;
        gear.Load = host.Load;
        for (std::uint32_t i = 0; i < NPCCount; ++i)
            gear.Characters[i] = { { i + 1, 99 }, 31, static_cast<std::uint8_t>(i), 1, 1 };
        const auto data = gear.Encode(NPCCount);
        REQUIRE(data.size() == sizeof(Loadouts) && gear.Encode(NPCCount + 1).empty());
        const auto received = Loadouts::Decode(data, host);
        const auto key = gear.Characters.back().Key;
        const auto* last = received.Find(key, 31);
        REQUIRE(last && last->Weapon == NPCCount - 1 && last->Suppressed && last->Reloading);
        REQUIRE(!received.Find(key, 0) && !received.Find(PartnerKey(0), 31));
        REQUIRE(!Loadouts::Decode(gear.Encode(1), host).Find(key, 31));
        REQUIRE(!Loadouts::Decode(data.first(data.size() - 1), host).Find(key, 31));
        REQUIRE(!Loadouts::Decode({}, host).Find(key, 31));
        for (auto* field : { &gear.Level, &gear.Unit, &gear.Load, &gear.Revision, &gear.Characters[0].Generation, &gear.Characters[0].Suppressed, &gear.Characters[0].Reloading })
        {
            ++*field;
            REQUIRE(!Loadouts::Decode(data, host).Find(key, 31));
            --*field;
        }
        gear.Characters[0].Key = key;
        REQUIRE(!Loadouts::Decode(data, host).Find(key, 31));
        gear.Characters[0].Key = PartnerKey(1);
        REQUIRE(!Loadouts::Decode(data, host).Find(key, 31));
    }

    /// Tests vertical separation, stale input and a new player using a vacated slot.
    void TestRescue()
    {
        campaign::RegroupHold hold;
        REQUIRE(!hold.Step(true, false, 0));
        REQUIRE(!hold.Step(true, false, 500) && hold.Progress() == .5f);
        REQUIRE(!hold.Step(false, false, 900) && hold.Progress() == 0);
        REQUIRE(!hold.Step(false, true, 1100));
        REQUIRE(!hold.Step(false, true, 2099));
        REQUIRE(hold.Step(false, true, 2100) && hold.Progress() == 0);
        REQUIRE(!hold.Step(false, true, 3100));
        REQUIRE(!hold.Step(false, false, 3150));
        REQUIRE(!hold.Step(true, false, 3200));
        REQUIRE(!hold.Step(false, true, 4010));
        REQUIRE(!hold.Step(false, true, 4200));
        REQUIRE(hold.Step(false, true, 5010));

        // Holding through a placement or losing two packets is never a second request.
        hold.Cancel();
        REQUIRE(!hold.Step(false, true, 8000));
        REQUIRE(!hold.Step(false, false, 8100));
        REQUIRE(!hold.Step(false, false, 8200, 750, 1));
        REQUIRE(!hold.Step(false, false, 8949, 750, 1));
        REQUIRE(hold.Step(false, false, 8950, 750, 1));
        REQUIRE(!hold.Step(false, false, 9900, 750, 1));
        REQUIRE(!hold.Step(true, false, 10000, ServerRules::NoRegroup, 2));
        REQUIRE(!hold.Step(true, false, 20000, ServerRules::NoRegroup, 3));
        REQUIRE(!hold.Step(true, false, 20001, 0, 3));
        REQUIRE(hold.Step(false, false, 20002, 0, 4));
        REQUIRE(hold.Step(true, false, 20003, 0, 4));
        REQUIRE(!hold.Step(true, false, 20004, 0, 4));
        REQUIRE(!hold.Step(false, false, 20005, 500, 5));
        hold.Cancel();
        REQUIRE(!hold.Step(false, false, 21000, 500, 5));

        campaign::RegroupHold remote;
        const auto sample = [&](std::uint64_t now, bool pressed = true, std::uint8_t serial = 0)
        {
            return remote.Receive(pressed, now, session::Session::InputLifetime, 1000, serial);
        };
        // A low rate guest sends updates 200 ms apart. The six
        // missing 50 ms intervals do not count towards the one-second hold.
        REQUIRE(!sample(0));
        for (unsigned i = 1; i <= 6; ++i)
            REQUIRE(!sample(i * 200));
        REQUIRE(!sample(1299));
        REQUIRE(sample(1300));
        REQUIRE(!sample(1600));
        REQUIRE(!sample(2300));
        REQUIRE(!sample(2310, false));
        REQUIRE(!sample(2400));
        REQUIRE(!sample(2600));
        REQUIRE(!sample(2700, false) && !remote.Progress());
        REQUIRE(!sample(2800));
        REQUIRE(!sample(3301) && !remote.Progress());
        REQUIRE(!sample(3401, false, 1));
        for (unsigned i = 1; i <= 6; ++i)
            REQUIRE(!sample(3401 + i * 200, false, 1));
        REQUIRE(sample(4701, false, 1));
        REQUIRE(!sample(6000, false, 1));
        REQUIRE(!sample(6100, false, 2));
        REQUIRE(!sample(6700, false, 2));
        REQUIRE(!sample(6800, false, 2) && !remote.Progress());

        Player body = {};
        body.Ready = body.Down = body.Unit = 1;
        Player helper = body;
        helper.Down = 0;
        helper.Playing = 1;
        helper.Feet = { 2.4f, 0.f, 0.f };
        REQUIRE(campaign::Rescue::InReach(body, helper));
        helper.Feet[1] = 2.3f;
        REQUIRE(!campaign::Rescue::InReach(body, helper));
        helper.Feet = {};
        helper.Unit = 2;
        REQUIRE(!campaign::Rescue::InReach(body, helper));
        helper.Unit = 1;
        helper.Down = 1;
        REQUIRE(!campaign::Rescue::InReach(body, helper));
        campaign::Rescue rescue = {};
        for (unsigned i = 0; i < 2500; i += 100)
            REQUIRE(!rescue.Step(4, i));
        REQUIRE(rescue.Progress() > .9f && !rescue.Step(7, 2500) && rescue.Progress() == 0);
        REQUIRE(!rescue.Step(7, 2600) && !rescue.Step(7, 3200) && rescue.Progress() == 0);
        REQUIRE(!rescue.Step(0, 3300));
        for (unsigned i = 3400; i < 5900; i += 100)
            REQUIRE(!rescue.Step(7, i));
        REQUIRE(rescue.Step(7, 5900) && rescue.Progress() == 1.f);
    }

    /// Exercises typed mission data and the opaque bits shared with death vectors.
    void TestMission()
    {
        REQUIRE(campaign::ValidStage(0, 1));
        REQUIRE(campaign::ValidStage(3, 2));
        REQUIRE(campaign::ValidStage(8, 7));
        REQUIRE(!campaign::ValidStage(0, 2));
        REQUIRE(!campaign::ValidStage(1, 0));
        REQUIRE(!campaign::ValidStage(2, 1));
        REQUIRE(!campaign::ValidStage(3, 6));
        REQUIRE(!campaign::ValidStage(255, 1));
        MissionReport report;
        REQUIRE(!report.Valid());
        report.Version = 1;
        report.Counts = { 1, 1, 3, 4, 6, 1, 1 };
        REQUIRE(report.Valid());
        for (auto& value : report.Counts)
        {
            const auto original = value;
            value = 128;
            REQUIRE(!report.Valid());
            value = original;
        }
        report.Counts[0] = 2;
        REQUIRE(!report.Valid());
        report.Counts[0] = 0;
        report.Version = 2;
        REQUIRE(!report.Valid());
        Mission state = {};
        state.Scores[5] = 14;
        state.Rows = { { 42, 2, 2 }, { 109, 0, 3 } };
        state.Actions = { 11, 58 };
        state.Pickups = { 0x7FC000007FC00000ull };
        auto bytes = state.Encode();
        REQUIRE(bytes.size() == 80);
        const auto copy = Mission::Decode(bytes);
        REQUIRE(copy && copy->Rows.size() == 2 && copy->Rows[1].ID == 109 && copy->Rows[0].Progress == 2);
        REQUIRE(copy->Scores == state.Scores && copy->Actions == state.Actions && copy->Pickups == state.Pickups);
        for (std::size_t size = 0; size < bytes.size(); ++size)
            REQUIRE(!Mission::Decode(Bytes(bytes).first(size)));
        for (const auto offset : { 0, 4, 8, 12, 32, 36, 48, 52 })
        {
            auto invalid = bytes;
            Write(invalid, offset, 0xFFFFFFFFu);
            REQUIRE(!Mission::Decode(invalid));
        }
        Write(bytes, 40, std::uint64_t(42));
        REQUIRE(!Mission::Decode(bytes));
        bytes = state.Encode();
        Write(bytes, 56, std::uint64_t(58));
        REQUIRE(!Mission::Decode(bytes));
        std::array<std::uint8_t, 46> event = {};
        event[8] = 6;
        Write(event, 38, *state.Pickups.begin());
        REQUIRE(RecordSize(Kind::World, event) == event.size());
        event[8] = 1;
        REQUIRE(!RecordSize(Kind::World, event));
    }

    /// Verifies that a pellet from another mission, incarnation or position cannot reach native replay.
    void TestShot()
    {
        Player shooter{};
        shooter.Ready = shooter.InMission = 1;
        shooter.Level = 5;
        shooter.Unit = 1;
        shooter.Load = 2;
        Player receiver = shooter;
        receiver.Load = 3;
        campaign::Shot shot{};
        shot.Level = 5;
        shot.Load = 2;
        shot.Target = 3;
        shooter.Weapon = 1;
        campaign::FireCadence cadence;
        REQUIRE(cadence.Accept(1, 1000, .1f));
        REQUIRE(!cadence.Ready(1, 1000));
        REQUIRE(!cadence.Accept(1, 1000, .1f));
        REQUIRE(!cadence.Accept(1, 1080, .1f));
        REQUIRE(cadence.Accept(1, 1100, .1f));
        REQUIRE(!cadence.Accept(1, 1100, std::numeric_limits<float>::quiet_NaN()));
        shot.Count = 1;
        shot.Range = 70;
        shot.Speed = 400;
        shot.Pellets[0] = { { 0, 1.5f, 0, 1 }, { 0, 0, 1, 0 } };
        REQUIRE(shot.Matches(60, shooter, receiver));
        REQUIRE(!shot.Matches(59, shooter, receiver));
        shooter.Weapon = 2;
        REQUIRE(!shot.Matches(60, shooter, receiver));
        shooter.Weapon = 1;
        ++receiver.Load;
        REQUIRE(!shot.Matches(60, shooter, receiver));
        --receiver.Load;
        shot.Count = 17;
        REQUIRE(!shot.Matches(572, shooter, receiver));
        shot.Count = 1;
        shot.Pellets[0].Origin[0] = 500;
        REQUIRE(!shot.Matches(60, shooter, receiver));
        shot.Pellets[0].Origin[0] = 0;
        shot.Pellets[0].Direction[0] = std::numeric_limits<float>::quiet_NaN();
        REQUIRE(!shot.Matches(60, shooter, receiver));
    }

    /// Verifies wire bounds, unaligned decoding and serial wrap.
    /// Validate item framing, mission addressing and rejection before native lookup.
    void TestTransfers()
    {
        using namespace campaign;
        const Parcel ammo = { 0x1234567887654321, { 1, -2.5f, 3 }, 20, ItemKind::Ammo, 4, 2, 3, true };
        Transfer transfer{ Exchange::Grant, 101, ammo };
        REQUIRE(transfer.Automatic());
        auto pending = transfer;
        pending.Action = Exchange::Claim;
        REQUIRE(pending.Automatic());
        pending.Item.Kind = ItemKind::Weapon;
        REQUIRE(!pending.Automatic());
        pending.Action = Exchange::Grant;
        REQUIRE(!pending.Automatic());
        pending.Item.Kind = ItemKind::Kit;
        REQUIRE(pending.Automatic());
        for (const auto action : { Exchange::Offer, Exchange::Remove, Exchange::Place, Exchange::Reject })
        {
            pending.Action = action;
            REQUIRE(!pending.Automatic());
        }
        auto record = transfer.Encode();
        record.Address(2, 41);
        REQUIRE(record.Targets(41) && !record.Targets(40));
        const auto copy = Transfer::Decode(record);
        REQUIRE(copy && copy->Action == Exchange::Grant && copy->Ticket == 101 && copy->Item.Same(ammo));
        REQUIRE(copy->Item.Point == ammo.Point && copy->Item.Amount == 20 && copy->Item.Owner == 3 && copy->Item.Unit == 2);
        REQUIRE(!ammo.Available(1) && ammo.Available(2) && ammo.Available(3));
        auto claim = ammo;
        claim.Unit = 3;
        REQUIRE(claim.Same(ammo));
        claim.Unit = 0;
        REQUIRE(!claim.Available(3));
        claim = ammo;
        claim.Dropped = false;
        REQUIRE(!claim.Available(3));
        Player owner{};
        owner.Feet = { 4.f, 3.f, 7.f };
        owner.View[3] = { 4.f, 4.6f, 7.f };
        owner.View[2] = { 0.f, 0.f, 1.f };
        const auto launch = Release::From(owner, ItemKind::Weapon);
        REQUIRE(launch.Origin[1] > 4.2f && launch.Origin[1] < 4.4f && launch.Origin[2] > 7.f);
        REQUIRE(launch.Linear[2] > 1.f && launch.Angular[0] > 0.f);
        owner.Stance = Player::Crouched;
        owner.View[0] = { 0.f, 0.f, -1.f };
        owner.View[2] = { 0.f, 1.f, 0.f };
        const auto low = Release::From(owner, ItemKind::Ammo);
        REQUIRE(low.Origin[1] < 4.f && low.Origin[0] > 4.f && low.Origin[2] == 7.f);
        REQUIRE(low.Linear[0] > 1.f && low.Linear[1] < 1.3f);

        Transfer motion{ Exchange::Move, 0, ammo };
        motion.Item.Point = launch.Origin;
        REQUIRE(motion.Item.Basis.Encode({ .Up = { 0, 0, 1 }, .Forward = { 0, -1, 0 } }));
        auto movement = motion.Encode();
        movement.Address(1, 87);
        REQUIRE(movement.Targets(87) && !movement.Targets(86));
        const auto received = Transfer::Decode(movement);
        REQUIRE(received && received->Action == Exchange::Move && received->Item.Key == ammo.Key);
        REQUIRE(received->Item.Point == launch.Origin && received->Item.Basis == motion.Item.Basis);
        auto corrupt = movement;
        Write(corrupt.Data, 10, std::uint64_t{});
        REQUIRE(!Transfer::Decode(corrupt));
        corrupt = movement;
        Write(corrupt.Data, 18, std::numeric_limits<float>::quiet_NaN());
        REQUIRE(!Transfer::Decode(corrupt));
        Write(movement.Data, 36, motion.Item.Basis.Up);
        REQUIRE(!Transfer::Decode(movement));

        auto other = ammo;
        other.Dropped = false;
        REQUIRE(!other.Same(ammo));
        Buffer buffer = {};
        std::copy_n(record.Data.begin(), Event::Short, buffer.begin() + 4);
        REQUIRE(RecordSize(Kind::World, buffer) == Event::Short + 4);
        REQUIRE(!RecordSize(Kind::World, Bytes(buffer).first(Event::Short + 3)));
        for (auto offset : { 7, 36, 39, 40, 41 })
        {
            auto invalid = record;
            invalid.Data[offset] = 255;
            REQUIRE(!Transfer::Decode(invalid));
        }
        record.Data[36] = 3;
        REQUIRE(!Transfer::Decode(record));
        Write(buffer, 22, std::numeric_limits<float>::infinity());
        REQUIRE(!RecordSize(Kind::World, buffer));
    }

    void TestWire()
    {
        Buffer packet = {};

        auto body = Output(packet).subspan(HeaderSize, StateSize);
        Player sample = {};
        sample.Feet = { 1, 2, 3 };
        sample.Weapon = 44;
        sample.Stance = Player::Crouched | Player::Using | Player::Suppressed | Player::Reloading;
        sample.Speed = 4;
        Receipts receipts = { 23, 6, 14, 10 };
        EncodeState(body, sample, receipts);
        REQUIRE(body[80] == 44 && Read<float>(body, 135) == 1 && Read<float>(body, 159) == 4);
        REQUIRE(Read<std::uint32_t>(body, 175) == 10);
        Frame<Kind::State> original;
        original.Routing = { Kind::State, 1, 5, 2, 9 };
        original.Payload = body;
        Buffer raw;
        auto stream = foundry::io::MemoryStream::Writable(raw);
        foundry::network::Packet::Writer writer(stream);
        REQUIRE(original.Write(writer));
        for (unsigned n = 0; n <= raw.size(); ++n)
        {
            Frame<Kind::State> decoded;
            const auto view = foundry::network::PacketView::Parse(Bytes(raw).first(n));
            REQUIRE((view && decoded.Read(*view)) == (n == stream.GetBytes().size()));
        }
        for (unsigned i = 77; i < 80; ++i)
        {
            body[i] = 2;
            REQUIRE(!DecodeState(body, sample, receipts));
            body[i] = 1;
        }
        sample.Stance = 0;
        REQUIRE(DecodeState(body, sample, receipts) && sample.Down && sample.Variant && sample.BonusM16A2);
        REQUIRE((sample.Stance & Player::Action) == Player::Reloading);
        REQUIRE((sample.Stance & ~Player::Action) == (Player::Crouched | Player::Using | Player::Suppressed));
        Write(body, 87, std::numeric_limits<float>::quiet_NaN());
        REQUIRE(!DecodeState(body, sample, receipts));
        REQUIRE(IsNewer(0, 0xFFFFFFFFu) && !IsNewer(1, 1) && !IsNewer(3, 4));

        Write(body, 0, 1u);
        Write(body, 4, 1500u);
        Write(body, 8, std::uint16_t(0));
        Write(body, 10, std::uint16_t(1100));
        REQUIRE(Validate(Kind::Mission, Bytes(packet).subspan(HeaderSize, 1114)));
        Write(body, 4, 262145u);
        REQUIRE(!Validate(Kind::Mission, Bytes(packet).subspan(HeaderSize, 1114)));
    }

    /// Validates player launch ranges, elapsed time and the host-only AI sides.
    void TestLaunch()
    {
        campaign::Launch shot = {};
        Player player = {};
        player.Ready = player.InMission = 1;
        shot.Type = campaign::Launch::Kind::Hand;
        shot.Side = 3;
        shot.Transform[3] = { 1, 2, 3, 1 };
        shot.Velocity = { 57, 0, -18, 0 };
        REQUIRE(shot.Matches(player, 1));
        shot.Age = 401;
        REQUIRE(!shot.Matches(player, 1));
        shot.Age = 400;
        shot.Transform[3][0] = 200;
        REQUIRE(!shot.Matches(player, 1));
        shot.Side = 0;
        REQUIRE(!shot.Matches(player, 1) && shot.Matches(player, 0));
        shot.Side = 1;
        REQUIRE(!shot.Matches(player, 1) && shot.Matches(player, 0));
        shot.Side = 2;
        REQUIRE(!shot.Matches(player, 0));
        shot.Side = 0;
        shot.Velocity[0] = std::numeric_limits<float>::quiet_NaN();
        REQUIRE(!shot.Matches(player, 0));
    }

    /// Projectile age includes both send and receive queues. Retries cannot extend a grenade's life.
    void TestAge()
    {
        session::Replication sender;
        session::Replication receiver;
        std::array<std::uint8_t, 134> grenade = {};
        grenade[4] = 3;
        Write(grenade, 44, std::uint16_t{ 27 });
        REQUIRE(sender.Send(Stream::World, grenade, 0, 1200));
        Buffer packet = {};
        auto& queue = sender.Outgoing.World;
        REQUIRE(queue.Pack(packet, 1240) == 146);
        REQUIRE(Read<std::uint16_t>(packet, 56) == 67);
        REQUIRE(queue.Pack(packet, 1470) == 146);
        REQUIRE(Read<std::uint16_t>(packet, 56) == 297);
        receiver.Accept(Kind::World, Bytes(packet).first(146), 2000);
        REQUIRE(receiver.Receive(Stream::World, grenade, 2110) == 134);
        REQUIRE(Read<std::uint16_t>(grenade, 44) == 407);
        REQUIRE(queue.Pack(packet, 120000) == 146);
        REQUIRE(Read<std::uint16_t>(packet, 56) == 65535);
    }

    /// A thin gate rotated in world space, with a turn in the path after it.
    void TestVolume()
    {
        std::array<std::array<float, 4>, 4> transform = {};
        transform[0][2] = -1;
        transform[1][1] = 1;
        transform[2][0] = 1;
        transform[3][0] = 12;
        const Vector extent = { .25f, 2, 1 };
        const campaign::Volume gate(transform, extent);
        const Vector before = { 0, 0, -13 };
        const Vector after = { 0, 0, -11 };
        REQUIRE(gate.Continuous(before, after));
        REQUIRE(gate.Crosses(before, after, { -.25f, -2, -1 }, 1.65f, false));
        REQUIRE(!gate.Crosses(before, before, { -.25f, -2, -1 }, 1.65f, false));
        REQUIRE(gate.Direction(before, after) == 1);
        REQUIRE(gate.Direction(after, before) == -1);
        REQUIRE(gate.Returned(before, 1) && !gate.Returned(after, 1));
        REQUIRE(gate.Returned(after, -1) && !gate.Returned(before, 0));
        REQUIRE(!gate.Returned({ 5, 0, -13 }, 1));
        REQUIRE(!gate.Returned({ 0, 0, -20 }, 1));
        REQUIRE(!gate.Continuous(after, { 0, 0, -7 }));

        // A regroup may be followed by several ordinary steps before the title next tests the gate.
        Path path;
        const auto next = path.Points.size();
        path.First = next - 1;
        path.End = next;
        path.Points.back() = before;
        REQUIRE(gate.Continues(path, next));
        path.Points[0] = after;
        path.Points[1] = before;
        path.End += 2;
        REQUIRE(gate.Continues(path, next));
        path.Points[0] = { 200, 18, -8 };
        REQUIRE(!gate.Continues(path, next));
        path.Points[1] = { 201, 18, -8 };
        REQUIRE(!gate.Continues(path, next));
        REQUIRE(gate.Continues(path, next + 1));
        path.First = next;
        REQUIRE(!gate.Continues(path, next));
        REQUIRE(!gate.Continues(path, path.End + 1));
        path.First = path.End;
        REQUIRE(!gate.Continues(path, path.End));
    }

    /// Local hit, late launch, native slot reuse, packet loss and reordered host verdicts.
    void TestRockets()
    {
        using campaign::Event;
        using campaign::Flight;
        using campaign::ProjectileContact;
        using Step = Flight::Step;
        constexpr std::uint64_t Tag = 0x134722BA00000402;
        constexpr ProjectileContact Local{ { 5, 0, -2 }, { 0, 1, 0 }, true, false };
        constexpr ProjectileContact Host{ { 6, 1, -2 }, { -1, 0, 0 }, true, true };
        constexpr std::array<float, 4> Velocity{ 30, 0, 0, 0 };
        for (std::uint8_t seat = 0; seat < Capacity; ++seat)
        {
            auto report = Flight(seat, Tag).Report(Host);
            for (std::uint8_t candidate = 0; candidate < Capacity; ++candidate)
                REQUIRE(Flight(candidate, Tag).Confirm(report) == (candidate == seat));
            report.Data[7] |= 0x80;
            REQUIRE(!Flight(seat, Tag).Confirm(report));
        }
        const auto event = Flight(7, Tag).Report(Host);
        REQUIRE(!event.Actor() && event.ID() == Tag);
        Flight early(7, Tag);
        REQUIRE(early.Update({}, Velocity, .04f) == Step::Advance);
        REQUIRE(!early.Stop(Local));
        REQUIRE(early.Update({}, Velocity, .04f) == Step::Hold);
        REQUIRE(!early.Stop(Host) && early.Result().Position == Local.Position);
        REQUIRE(early.Confirm(event));
        REQUIRE(early.Result().Position == Host.Position && early.Result().Direction == Host.Direction);
        REQUIRE(early.Result().Alternate && early.Result().Detonate);
        REQUIRE(early.Update({}, Velocity, .04f) == Step::Finish);
        REQUIRE(!early.Confirm(event));
        REQUIRE(!Flight(1, Tag).Confirm(event));
        REQUIRE(!Flight(7, Tag + 1).Confirm(event));
        REQUIRE(!Flight(7, Tag + (1ull << 32)).Confirm(event));
        REQUIRE(!Flight().Active());

        Flight late(7, Tag);
        REQUIRE(late.Confirm(event));
        REQUIRE(late.Update({}, Velocity, .04f) == Step::Advance);
        REQUIRE(late.Update({ 5, 0, 0, 1 }, Velocity, .04f) == Step::Finish);
        REQUIRE(late.Stop(Local) && late.Result().Direction == Host.Direction);
        Flight lost(7, Tag);
        REQUIRE(!lost.Stop(Local));
        for (unsigned i = 0; i < 3; ++i)
            REQUIRE(lost.Update({}, Velocity, .1f) == Step::Hold);
        REQUIRE(lost.Update({}, Velocity, .1f) == Step::Finish);
        REQUIRE(lost.Result().Position == Local.Position && !lost.Result().Alternate);

        std::array<std::uint8_t, 4 + Event::Short> wire = {};
        std::copy_n(event.Data.begin(), Event::Short, wire.begin() + 4);
        REQUIRE(RecordSize(Kind::World, wire) == wire.size());
        REQUIRE(!RecordSize(Kind::World, Bytes(wire).first(wire.size() - 1)));
        for (unsigned i = 22; i < wire.size(); i += 4)
        {
            auto invalid = wire;
            Write(invalid, i, 0x7FC00000u);
            REQUIRE(!RecordSize(Kind::World, invalid));
        }
        wire[12] = 1;
        REQUIRE(!RecordSize(Kind::World, wire));
        wire[12] = 0;
        wire[11] = 64;
        REQUIRE(!RecordSize(Kind::World, wire));
        wire[11] = Capacity;
        REQUIRE(!RecordSize(Kind::World, wire));
        wire[11] = 0;
        Write(wire, 14, std::uint64_t{});
        REQUIRE(!RecordSize(Kind::World, wire));
        auto invalid = event;
        Write(invalid.Data, 18, 33000.f);
        REQUIRE(!Flight(7, Tag).Confirm(invalid));
    }

    /// A delayed death cannot kill the same spawn on a retry or score on another peer.
    void TestDestinations()
    {
        using campaign::Event;
        using campaign::Operation;
        Event death(Operation::Death);
        death.Data[9] = 2;
        death.Data[19] = 0x20;
        death.Data[20] = Event::Hit;
        REQUIRE(!death.Targets(33));
        REQUIRE(death.GetGeneration() == 0);
        death.SetGeneration(31);
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            const std::uint8_t load = slot + 10;
            death.Address(slot, load);
            REQUIRE(death.GetGeneration() == 31);
            REQUIRE(death.Targets(load));
            REQUIRE(!death.Targets(load + 1));
            REQUIRE(((death.Data[20] & Event::Credit) != 0) == (slot == 2));
            REQUIRE((death.Data[20] & Event::Hit) && death.Data[19] == 0x20);
        }
        for (auto type : { Operation::Prop, Operation::Motion, Operation::Script, Operation::Wound, Operation::Projectile, Operation::Flow, Operation::Objective, Operation::Impact })
        {
            Event event(type);
            event.Address(3, 0xFF);
            REQUIRE(event.Targets(0xFF));
            REQUIRE(!event.Targets(0));
        }
        REQUIRE(!Event(static_cast<Operation>(255)).Targets(1));

        std::array<std::uint8_t, 4 + Event::Short> swing = {};
        swing[8] = 4; // A legacy client ray cannot be interpreted as a server motion record.
        Write(swing, 42, 0xFFFFFFFFu);
        REQUIRE(!RecordSize(Kind::World, swing));
        Write(swing, 26, 0xFFFFFFFFu);
        REQUIRE(!RecordSize(Kind::World, swing));
        std::array<std::uint8_t, 4 + Event::Short> step = {};
        // A client cannot ask to fire an area by reporting the script key and two points.
        step[8] = 7;
        step[11] = 3;
        Write(step, 14, std::uint64_t{ 0x72AE2D2C5038DE03 });
        REQUIRE(!RecordSize(Kind::World, step));
    }

    /// A private reaction cannot be redirected, and a moving fixture must be delivered whole.
    void TestDamageRecords()
    {
        using campaign::Event;
        std::array<std::uint8_t, 4 + Event::Short> wound = {};
        wound[8] = static_cast<std::uint8_t>(Operation::Wound);
        wound[11] = 1;
        Write(wound, 14, 11u);
        Write(wound, 18, 156.f);
        REQUIRE(RecordSize(Kind::World, wound) == wound.size());
        wound[12] = 1;
        REQUIRE(!RecordSize(Kind::World, wound));
        wound[12] = 0;
        Write(wound, 18, -1.f);
        REQUIRE(!RecordSize(Kind::World, wound));
        Write(wound, 18, 156.f);
        Write(wound, 22, 0x7fc00000u);
        REQUIRE(!RecordSize(Kind::World, wound));
        std::array<std::uint8_t, 4 + Event::Motion> motion = {};
        motion[8] = static_cast<std::uint8_t>(Operation::Motion);
        Write(motion, 14, std::uint64_t{ 1 });
        motion[22] = motion[25] = 1;
        Write(motion, 50, 1.f);
        REQUIRE(RecordSize(Kind::World, motion) == motion.size());
        REQUIRE(!RecordSize(Kind::World, Bytes(motion).first(motion.size() - 1)));
        motion[12] = 2;
        REQUIRE(!RecordSize(Kind::World, motion));
        motion[12] = 0;
        motion[24] = 2;
        REQUIRE(!RecordSize(Kind::World, motion));
        motion[24] = 1;
        for (std::uint8_t state = 0; state != 4; ++state)
        {
            motion[11] = state;
            REQUIRE(RecordSize(Kind::World, motion) == motion.size());
        }
        motion[11] = 4;
        REQUIRE(!RecordSize(Kind::World, motion));
        motion[11] = 0;
        Write(motion, 74, 0xff800000u);
        REQUIRE(!RecordSize(Kind::World, motion));

        std::array<std::uint8_t, 4 + Event::Short> link = {};
        link[8] = static_cast<std::uint8_t>(Operation::Script);
        Write(link, 14, std::uint64_t{ 42 });
        link[11] = link[25] = 1;
        link[24] = 16;
        REQUIRE(RecordSize(Kind::World, link) == link.size());
        REQUIRE(!RecordSize(Kind::World, Bytes(link).first(link.size() - 1)));
        for (auto at : { 11, 12, 14, 24, 25, 26, 27 })
        {
            auto invalid = link;
            invalid[at] = at == 11 || at == 14 ? 0 : 255;
            REQUIRE(!RecordSize(Kind::World, invalid));
        }
    }

    /// A replaying guest retains live changes, including a whole wave killed before its first receipt.
    void TestWorldWindow()
    {
        session::Replication sender;
        session::Replication receiver;
        auto& queue = sender.Outgoing.World;
        std::array<std::uint8_t, 42> event = {};
        event[7] = 1;
        constexpr std::array Replay = { Operation::Item, Operation::Objective, Operation::Prop };
        for (unsigned i = 0; i < 20; ++i)
        {
            event[4] = static_cast<std::uint8_t>(Replay[i % Replay.size()]);
            event[10] = i;
            REQUIRE(sender.Send(Stream::World, event, 0));
        }
        for (const auto operation : Replay)
        {
            event[4] = static_cast<std::uint8_t>(operation);
            REQUIRE(!sender.Send(Stream::World, event, 0));
        }
        REQUIRE(queue.GetSequence() == 20 && !sender.NeedsResync);
        event[4] = static_cast<std::uint8_t>(Operation::Death);
        for (unsigned i = 0; i < NPCCount; ++i)
        {
            event[10] = 20 + i;
            REQUIRE(sender.Send(Stream::World, event, 0));
        }
        event[4] = static_cast<std::uint8_t>(Operation::Item);
        event[10] = 20 + NPCCount;
        REQUIRE(!sender.Send(Stream::World, event, 0));
        Buffer packet = {};
        const auto transfer = [&]
        {
            const auto batch = Bytes(packet).first(queue.Pack(packet));
            REQUIRE(!batch.empty() && Validate(Kind::World, batch));
            receiver.Accept(Kind::World, batch);
            receiver.Accept(Kind::World, batch);
            sender.AcknowledgeRecords(receiver.GetReceipts());
        };
        transfer();
        REQUIRE(sender.Send(Stream::World, event, 0));
        transfer();
        REQUIRE(queue.Size() == 0);
        for (unsigned i = 0; i < 21 + NPCCount; ++i)
        {
            REQUIRE(receiver.Receive(Stream::World, event) == event.size());
            REQUIRE(event[10] == i);
            auto expected = Operation::Death;
            if (i < 20)
                expected = Replay[i % Replay.size()];
            else if (i == 20 + NPCCount)
                expected = Operation::Item;
            REQUIRE(event[4] == static_cast<std::uint8_t>(expected));
        }
        REQUIRE(!receiver.Receive(Stream::World, event));
    }

    /// A permanently stalled guest must restore a fresh baseline before receiving more live changes.
    void TestWorldOverflow()
    {
        session::Replication sender;
        auto& queue = sender.Outgoing.World;
        std::array<std::uint8_t, 42> event = {};
        event[4] = static_cast<std::uint8_t>(Operation::Death);
        for (unsigned i = 0; i < queue.Depth; ++i)
            REQUIRE(sender.Send(Stream::World, event, 0));
        REQUIRE(!queue.Available());
        queue.Acknowledge(queue.GetSequence() + 1);
        queue.Acknowledge(queue.GetSequence() + 0x80000000u);
        queue.Acknowledge(0);
        REQUIRE(!queue.Available());
        event[4] = static_cast<std::uint8_t>(Operation::Prop);
        REQUIRE(!sender.Send(Stream::World, event, 0) && !sender.NeedsResync);
        event[4] = 0;
        REQUIRE(!sender.Send(Stream::World, event, 0) && !sender.NeedsResync);
        event[4] = static_cast<std::uint8_t>(Operation::Flow);
        REQUIRE(!sender.Send(Stream::World, event, 0) && sender.NeedsResync);
        queue.Acknowledge(queue.GetSequence());
        REQUIRE(!sender.Send(Stream::World, event, 0));
        sender.Reset();
        REQUIRE(!sender.NeedsResync && sender.Send(Stream::World, event, 0));
        REQUIRE(queue.GetSequence() == 1 && queue.Size() == 1);
    }

    /// Expiring shots during a local pause preserves confirmations, fresh shots and world events.
    void TestPausedShots()
    {
        session::Replication sender;
        session::Replication receiver;
        Buffer packet = {};
        std::array<std::uint8_t, 60> shot = {};
        shot[7] = 1;
        for (unsigned i = 0; i < 3; ++i)
        {
            shot[4] = i;
            REQUIRE(sender.Send(Stream::Shots, shot, 0));
            receiver.Accept(Kind::Shots, Bytes(packet).first(sender.Outgoing.Shots.Pack(packet)), 500 + i);
            sender.AcknowledgeRecords(receiver.GetReceipts());
        }
        REQUIRE(receiver.Receive(Stream::Shots, {}, 751) == shot.size());
        REQUIRE(receiver.Receive(Stream::Shots, shot, 751) == shot.size() && shot[4] == 1);
        REQUIRE(receiver.Receive(Stream::Shots, shot, 753) == 0);
        REQUIRE(receiver.GetReceipts().Shots == 3);
        REQUIRE(sender.Send(Stream::Shots, shot, 0));
        receiver.Accept(Kind::Shots, Bytes(packet).first(sender.Outgoing.Shots.Pack(packet)), 900);
        REQUIRE(receiver.Receive(Stream::Shots, shot, 901) == shot.size());
        REQUIRE(receiver.GetReceipts().Shots == 4);

        std::array<std::uint8_t, 42> event = {};
        event[4] = 1;
        REQUIRE(sender.Send(Stream::World, event, 0));
        receiver.Accept(Kind::World, Bytes(packet).first(sender.Outgoing.World.Pack(packet)), 500);
        REQUIRE(receiver.Receive(Stream::World, event, 9000) == event.size());
    }

    /// Catch-up can lose any number of intermediate values without replaying an old link twice.
    void TestAreaSequence()
    {
        AreaSequence owner = {};
        owner.Load = 7;
        owner.Level = 3;
        owner.Unit = 4;
        owner.Table = 0xAABC1234;
        owner.Indices = { 2, 0, 1 };
        auto guest = owner;
        guest.Indices = {};
        const auto current = owner.Encode(3);
        REQUIRE(guest.Pending(current, 3, 0).size() == 3);
        REQUIRE(guest.Pending(current, 3, 1).empty());
        guest.Indices[0] = 2;
        const auto missing = guest.Pending(current, 3, 1);
        REQUIRE(missing.size() == 2 && missing[0] == 0 && missing[1] == 1);
        REQUIRE(guest.Pending(owner.Encode(1), 3, 1).empty());
        REQUIRE(guest.Pending(current, 2, 1).empty());
        REQUIRE(owner.Encode(AreaSequence::Limit + 1).empty());
        ++guest.Load;
        REQUIRE(guest.Pending(current, 3, 1).empty());
        --guest.Load;
        ++guest.Table;
        REQUIRE(guest.Pending(current, 3, 1).empty());
        --guest.Table;
        owner.Indices[2] = 2;
        REQUIRE(guest.Pending(current, 3, 1).empty());
        owner.Indices[2] = 3;
        REQUIRE(guest.Pending(current, 3, 1).empty());
        REQUIRE(AreaSequence::Channel(4) != AreaSequence::Channel(5));
    }

    /// Exercises packet loss, reordering, duplicate suppression and backpressure.
    void TestDelivery()
    {
        session::Replication sender;
        session::Replication receiver;
        Buffer packet = {};
        std::array<std::uint8_t, 60> shot = {};
        REQUIRE(!sender.Send(Stream::Shots, shot, 0));
        shot[7] = 1;
        for (unsigned i = 0; i < 32; ++i)
        {
            shot[4] = i;
            REQUIRE(sender.Send(Stream::Shots, shot, 0));
        }
        REQUIRE(!sender.Send(Stream::Shots, shot, 0));
        auto& queue = sender.Outgoing.Shots;
        REQUIRE(!queue.Pack({}) && !queue.Pack(Output(packet).first(7)));
        const auto count = queue.Pack(packet);
        REQUIRE(count + HeaderSize <= BatchLimit && count + 64 + HeaderSize > BatchLimit);
        Buffer retry = {};
        REQUIRE(queue.Pack(retry) == count && retry == packet);
        REQUIRE(!receiver.Incoming.Shots.Push(Bytes(packet).subspan(72, 64), false));
        receiver.Accept(Kind::Shots, Bytes(packet).first(count));
        receiver.Accept(Kind::Shots, Bytes(packet).first(count));
        REQUIRE(receiver.GetReceipts().Shots == 17);
        sender.AcknowledgeRecords(receiver.GetReceipts());
        receiver.Accept(Kind::Shots, Bytes(packet).first(queue.Pack(packet)));
        REQUIRE(receiver.GetReceipts().Shots == 32);
        sender.AcknowledgeRecords(receiver.GetReceipts());
        REQUIRE(queue.Pack(packet) == 0);
        for (unsigned i = 0; i < 32; ++i)
        {
            REQUIRE(receiver.Receive(Stream::Shots, {}) == shot.size());
            REQUIRE(receiver.Receive(Stream::Shots, shot) == shot.size() && shot[4] == i);
        }
        REQUIRE(!receiver.Receive(Stream::Shots, shot));
    }

    /// @return A ready simulated player.
    Player Pose()
    {
        Player player = {};
        player.Load = 1;
        player.Level = 5;
        player.Unit = 1;
        player.InMission = player.Playing = player.Ready = 1;
        return player;
    }

    /// Cross a retry and an area boundary after transmission but before the guest samples the socket.
    void TestPopulation()
    {
        auto host = std::make_unique<Node>(Image);
        auto guest = std::make_unique<Node>(Image);
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
        REQUIRE(guest->Campaign.Start(Role::Guest, Loopback, host->Campaign.GetRoom().Port, "Guest"));
        auto local = Pose();
        auto remote = local;
        Population original;
        original.Revision = 0;
        original.Level = local.Level;
        REQUIRE(original.Matches(local, remote));
        Population packet;
        packet.Level = local.Level;
        packet.Unit = local.Unit;
        packet.Guest = remote.Load;
        REQUIRE(!packet.Matches(local, remote));
        packet.Host = local.Load;
        REQUIRE(packet.Matches(local, remote));
        ++packet.Unit;
        REQUIRE(!packet.Matches(local, remote));
        packet.Revision = 2;
        packet.Unit = local.Unit;
        REQUIRE(!packet.Matches(local, remote));
        std::uint64_t now = 0;
        for (unsigned i = 0; i < 20; ++i)
        {
            now += 34;
            Tick(*guest, now, remote);
            Tick(*host, now, local);
        }
        REQUIRE(guest->Campaign.GetRoom().Local == 1);
        std::array<std::uint8_t, NPCSize> actor = { 91 };
        Buffer output = {};
        const auto receive = [&]
        {
            now += 34;
            host->Service.Poll();
            host->Campaign.BeginFrame(now, local);
            REQUIRE(host->Campaign.Send(1, Stream::NPC, actor));
            host->Campaign.EndFrame();
            Tick(*guest, now, remote);
            return guest->Campaign.Receive(0, Stream::NPC, output);
        };
        REQUIRE(receive() == actor.size() && output[0] == 91);
        ++remote.Load;
        REQUIRE(!receive());
        REQUIRE(!receive());
        // Local reload labels are not a server retry and cannot rebind a live seat.
        REQUIRE(host->Campaign.GetPlayer(1)->Load == local.Load);
        --remote.Load;
        REQUIRE(!receive());
        REQUIRE(receive() == actor.size());
        ++remote.Unit;
        REQUIRE(!receive());
        ++local.Unit;
        REQUIRE(receive() == actor.size());
        // An update already buffered by the receiver must expire too.
        now += 34;
        host->Service.Poll();
        host->Campaign.BeginFrame(now, local);
        REQUIRE(host->Campaign.Send(1, Stream::NPC, actor));
        host->Campaign.EndFrame();
        Tick(*guest, now, remote);
        ++remote.Unit;
        Tick(*guest, now + 1, remote);
        REQUIRE(!guest->Campaign.Receive(0, Stream::NPC, output));
    }

    /// Verifies that discovery returns a usable endpoint without consuming a slot.
    void TestDiscovery()
    {
        auto host = std::make_unique<Node>(Image);
        auto browser = std::make_unique<Node>(Image);
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, 0, "Campaign"));
        REQUIRE(browser->Campaign.Start(Role::Discover, Loopback, host->Campaign.GetRoom().Port, "Local"));
        for (unsigned i = 0; i < 4; ++i)
        {
            Tick(*browser, 500 * i, {});
            Tick(*host, 500 * i, {});
        }
        REQUIRE(browser->Campaign.GetOffers().size() == 1 && host->Campaign.GetRoom().Members == 1);
        const auto room = browser->Campaign.GetOffers().front();
        REQUIRE(!room.Full && !room.Different && std::string_view(room.Name.data()) == "Campaign" && std::string_view(room.Address.data()) == Loopback);
        Tick(*browser, 1501, {});
        Tick(*browser, 3502, {});
        REQUIRE(browser->Campaign.GetOffers().empty());
        browser->Campaign.Stop();
        REQUIRE(browser->Campaign.GetOffers().empty());
        REQUIRE(browser->Campaign.Start(Role::Guest, room.Address.data(), room.Port, "Local"));
        Tick(*browser, 4000, {});
        Tick(*host, 4000, {});
        Exchange(*host, *browser, 4010);
        REQUIRE(browser->Campaign.GetRoom().Local == 1);
    }

    /// Report an incompatible host without consuming a seat. Keep retrying if the server goes away.
    void TestRevision()
    {
        auto host = std::make_unique<Node>(Image);
        auto guest = std::make_unique<Node>("1123456789abcdef0123456789abcdef01234567");
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
        const auto port = host->Campaign.GetRoom().Port;
        REQUIRE(guest->Campaign.Start(Role::Discover, Loopback, port, "Browser"));
        Tick(*guest, 40000, {});
        Tick(*host, 40000, {});
        Tick(*guest, 40010, {});
        REQUIRE(guest->Campaign.GetOffers().size() == 1 && guest->Campaign.GetOffers().front().Different);
        guest->Campaign.Stop();
        REQUIRE(guest->Campaign.Start(Role::Guest, Loopback, port, "Guest"));
        Tick(*guest, 60000, {});
        REQUIRE(guest->Campaign.GetRoom().Error == JoinError::None);
        Tick(*host, 60000, {});
        Exchange(*host, *guest, 60010);
        REQUIRE(guest->Campaign.GetRoom().Error == JoinError::Revision && guest->Campaign.GetRoom().Local == Unassigned);
        REQUIRE(host->Campaign.GetRoom().Members == 1);
        host->Campaign.Stop();
        Tick(*guest, 65100, {});
        REQUIRE(guest->Campaign.GetRoom().Error == JoinError::Unanswered);
        host = std::make_unique<Node>("1123456789abcdef0123456789abcdef01234567");
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, port, "Compatible"));
        Tick(*guest, 66000, {});
        Tick(*host, 66000, {});
        Exchange(*host, *guest, 66010);
        REQUIRE(guest->Campaign.GetRoom().Error == JoinError::None && guest->Campaign.GetRoom().Local == 1);
        REQUIRE(host->Campaign.GetRoom().Members == 3);
    }

    /// Every incompatible peer must be rejected before its first roster entry.
    void TestCompatibility()
    {
        auto host = std::make_unique<Node>(Image);
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, 0, "Server"));
        const auto reject = [&](JoinError expected, auto change)
        {
            auto guest = std::make_unique<Node>(Image);
            auto changed = Stock(Image);
            change(changed);
            guest->Campaign.SetInstallation(changed);
            REQUIRE(guest->Campaign.Start(Role::Guest, Loopback, host->Campaign.GetRoom().Port, "Guest"));
            Exchange(*host, *guest, 100);
            REQUIRE(guest->Campaign.GetRoom().Error == expected);
            REQUIRE(guest->Campaign.GetRoom().Local == Unassigned);
            REQUIRE(host->Campaign.GetRoom().Members == 1 && !host->Campaign.GetParticipant(1));
            if (expected != JoinError::Protocol)
                REQUIRE(!guest->Campaign.GetMismatch().empty());
        };
        reject(JoinError::Protocol, [](auto& peer)
        {
            ++peer.Protocol;
        });
        reject(JoinError::Runtime, [](auto& peer)
        {
            peer.Runner += "-dev";
        });
        reject(JoinError::Runtime, [](auto& peer)
        {
            peer.JIT += "-dev";
        });
        reject(JoinError::Runtime, [](auto& peer)
        {
            peer.Kernel += "-dev";
        });
        reject(JoinError::Runtime, [](auto& peer)
        {
            ++peer.Runtime.API;
        });
        reject(JoinError::Runtime, [](auto& peer)
        {
            peer.Runtime.Version += "-dev";
        });
        reject(JoinError::Mods, [](auto& peer)
        {
            peer.Mods.front().Version += "-dev";
        });
        reject(JoinError::Mods, [](auto& peer)
        {
            peer.Mods.front().Namespace = "another";
        });
        reject(JoinError::Mods, [](auto& peer)
        {
            peer.Mods.push_back({ "ffffffff-0000-0000-0000-000000000001", "example", "example", "1.0.0", 66 });
        });
    }

    /// The console delegates to one connection, never to a name or to the next occupant.
    void TestOperators()
    {
        using foundry::network::Transport;
        auto host = std::make_unique<Node>(Image);
        auto first = std::make_unique<Node>(Image);
        auto& server = host->Campaign;
        auto& client = first->Campaign;
        REQUIRE(server.StartDedicated(Loopback, 0, "Server"));
        REQUIRE(!server.SetOperator(0, true) && !server.SetOperator(1, true) && !server.SetOperator(Capacity, true));
        const auto port = server.GetRoom().Port;
        REQUIRE(client.Start(Role::Guest, Loopback, port, "One"));
        server.SetAdministration({ 0, 5, 2 }, 0);
        Exchange(*host, *first, 100);
        Exchange(*host, *first, 134);
        const auto status = client.GetRoom().Control;
        REQUIRE(!status.Operator && status.Level == 5 && status.Difficulty == 2 && status.Revision);
        REQUIRE(!client.Request({ Decision::Start, 3, 2 }) && !client.SetOperator(1, true));

        // Bypass the UI and send a well-formed order directly on the assigned connection.
        const auto sender = first->Service.GetContexts().GetContext("multiplayer:campaign").GetLocalClient();
        Frame<Kind::Order> message;
        message.Routing = { Kind::Order, 1, server.GetParticipant(1), server.GetParticipant(0), 1000 };
        Buffer body = {};
        Write(body, 0, status.Revision);
        body[4] = static_cast<std::uint8_t>(Decision::Start);
        body[5] = 5;
        message.Payload = Bytes(body).first(8);
        REQUIRE(sender->Send(message, Transport::TCP).has_value());
        Exchange(*host, *first, 150);
        REQUIRE(!server.TakeOrder());
        REQUIRE(server.SetOperator(1, true));
        Exchange(*host, *first, 200);
        const auto granted = client.GetRoom().Control;
        REQUIRE(granted.Operator && granted.Revision != status.Revision);
        REQUIRE(!client.Request({ Decision::Start, 2, 0 }) && !client.Request({ Decision::Retry, 1 }));
        REQUIRE(client.Request({ Decision::Start, 3, 2 }));
        Exchange(*host, *first, 250);
        REQUIRE(server.SetOperator(1, false));
        REQUIRE(!server.TakeOrder());
        REQUIRE(server.SetOperator(1, true));
        Exchange(*host, *first, 300);
        Write(body, 0, granted.Revision);
        REQUIRE(sender->Send(message, Transport::TCP).has_value());
        Exchange(*host, *first, 350);
        REQUIRE(!server.TakeOrder());
        REQUIRE(client.Request({ Decision::Start, 1, 3 }));
        Exchange(*host, *first, 400);
        const auto order = server.TakeOrder();
        REQUIRE(order && order->Action == Decision::Start && order->Level == 1 && order->Difficulty == 3);
        REQUIRE(!server.TakeOrder());
        server.SetAdministration({ 0, 1, 3, false, true }, 1);
        Exchange(*host, *first, 450);
        REQUIRE(client.Request({ Decision::Retry }));
        Exchange(*host, *first, 500);
        server.SetAdministration({ 0, 1, 3, false, true }, 2);
        REQUIRE(!server.TakeOrder());
        Exchange(*host, *first, 550);
        REQUIRE(client.Request({ Decision::Lobby }));
        Exchange(*host, *first, 600);
        const auto occupant = server.GetMember(1);
        REQUIRE(occupant.ID && !client.GetMember(1).ID);
        REQUIRE(!server.GetMember(Capacity).ID);
        client.Stop();
        // A nonblocking socket poll can finish before loopback reports EOF.
        // Keep the campaign clock fixed so an idle timeout cannot pass this check.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(500);
        while (server.GetMember(1).ID && std::chrono::steady_clock::now() < deadline)
        {
            Tick(*host, 650, {});
            if (server.GetMember(1).ID)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        REQUIRE(!server.GetMember(1).ID);
        REQUIRE(!server.IsOperator(1) && !server.TakeOrder());
        REQUIRE(client.Start(Role::Guest, Loopback, port, "One"));
        Exchange(*host, *first, 700);
        REQUIRE(client.GetRoom().Local == 1 && !client.GetRoom().Control.Operator && !server.IsOperator(1));
        REQUIRE(server.GetMember(1).ID && server.GetMember(1) != occupant);
    }

    /// A forged route, replayed recipient or server-only frame cannot replace another player's sample.
    void TestIsolation()
    {
        using foundry::network::Transport;
        auto host = std::make_unique<Node>(Image);
        auto first = std::make_unique<Node>(Image);
        auto second = std::make_unique<Node>(Image);
        REQUIRE(host->Campaign.StartDedicated(Loopback, 0, "Dedicated"));
        const auto room = host->Service.GetContexts().GetContext("multiplayer:campaign");
        REQUIRE(room.GetLocalServer() && !room.GetLocalClient() && room.GetLocalServer()->GetClients().empty());
        REQUIRE(!host->Campaign.GetRoom().Members);
        const auto port = host->Campaign.GetRoom().Port;
        REQUIRE(first->Campaign.Start(Role::Guest, Loopback, port, "One"));
        Exchange(*host, *first, 100);
        REQUIRE(second->Campaign.Start(Role::Guest, Loopback, port, "Two"));
        Exchange(*host, *second, 200);
        for (unsigned i = 0; i < 10; ++i)
        {
            const auto now = 250 + 34 * i;
            Tick(*host, now, Pose());
            Tick(*first, now, Pose());
            Tick(*second, now, Pose());
        }
        REQUIRE(host->Campaign.GetRoom().Members == 6 && first->Campaign.GetRoom().Members == 6);
        REQUIRE(first->Campaign.GetRoom().Dedicated && first->Campaign.GetRoom().Local == 1);
        REQUIRE(host->Campaign.GetRoom().GetLocalPlayer() == Unassigned);
        REQUIRE(!host->Campaign.GetPlayer(0) && !first->Campaign.GetPlayer(0));
        REQUIRE(host->Campaign.GetSample(0) && first->Campaign.GetSample(0));
        REQUIRE(second->Campaign.GetRoom().Local == 2);
        const auto sender = first->Service.GetContexts().GetContext("multiplayer:campaign").GetLocalClient();
        const auto server = host->Campaign.GetParticipant(0);
        auto forged = Pose();
        forged.Feet[0] = 1234;
        Buffer body;
        EncodeState(body, forged, {});
        Frame<Kind::State> message;
        message.Routing = { Kind::State, 2, host->Campaign.GetParticipant(2), server, 500 };
        message.Payload = Bytes(body).first(StateSize);
        REQUIRE(sender->Send(message, Transport::UDP).has_value());
        message.Routing = { Kind::State, 1, host->Campaign.GetParticipant(1), server + 1, 501 };
        REQUIRE(sender->Send(message, Transport::UDP).has_value());
        message.Routing.Recipient = server;
        REQUIRE(sender->Send(message, Transport::TCP).has_value());
        // A perfectly routed, well-formed guest pose is still a forbidden message.
        REQUIRE(sender->Send(message, Transport::UDP).has_value());
        message.Routing = { Kind::State, 0x21, host->Campaign.GetParticipant(1), host->Campaign.GetParticipant(2), 503 };
        REQUIRE(sender->Send(message, Transport::UDP).has_value());
        // Well-formed host shot records must never enter a server replay queue from a guest.
        Frame<Kind::Shots> fabricated;
        fabricated.Routing = { Kind::Shots, 1, host->Campaign.GetParticipant(1), server, 504 };
        body = {};
        body[4] = 1;
        Write(body, 8, 1u);
        body[19] = 1;
        fabricated.Payload = Bytes(body).first(72);
        REQUIRE(Validate(Kind::Shots, fabricated.Payload));
        REQUIRE(sender->Send(fabricated, Transport::TCP).has_value());
        REQUIRE(!first->Campaign.Send(0, Stream::Shots, fabricated.Payload.subspan(12)));
        Frame<Kind::World> world;
        world.Routing = { Kind::World, 1, host->Campaign.GetParticipant(1), server, 505 };
        body = {};
        body[4] = 1;
        Write(body, 8, 1u);
        const campaign::Transfer grant = { campaign::Exchange::Grant, 42, { 33, {}, 12, campaign::ItemKind::Weapon, 1, 1, 1, true } };
        const auto event = grant.Encode();
        std::copy_n(event.Data.begin(), campaign::Event::Short, body.begin() + 12);
        world.Payload = Bytes(body).first(12 + campaign::Event::Short);
        REQUIRE(Validate(Kind::World, world.Payload));
        REQUIRE(sender->Send(world, Transport::TCP).has_value());
        Frame<Kind::Value> value;
        value.Routing = { Kind::Value, 1, host->Campaign.GetParticipant(1), server, 502 };
        Write(body, 0, PauseChannel);
        Write(body, 4, server);
        body[8] = 1;
        value.Payload = Bytes(body).first(9);
        REQUIRE(sender->Send(value, Transport::TCP).has_value());
        for (unsigned i = 0; i < 12; ++i)
        {
            first->Service.Poll();
            host->Service.Poll();
            second->Service.Poll();
        }
        REQUIRE(second->Campaign.GetPlayer(1) && second->Campaign.GetPlayer(1)->Feet == Pose().Feet);
        REQUIRE(host->Campaign.GetPlayer(1) && host->Campaign.GetPlayer(1)->Feet == Pose().Feet);
        REQUIRE(host->Campaign.GetPlayer(2) && host->Campaign.GetPlayer(2)->Feet == Pose().Feet);
        REQUIRE(host->Campaign.GetValue(PauseChannel).empty());
        REQUIRE(!host->Campaign.Receive(1, Stream::Shots, body));
        REQUIRE(!host->Campaign.Receive(1, Stream::World, body));
        first->Campaign.Stop();
        Exchange(*host, *second, 800);
        REQUIRE(host->Campaign.GetRoom().Members == 4 && room.GetLocalServer()->GetClients().size() == 1);
        host->Campaign.Stop();
        REQUIRE(!room && !host->Service.GetContexts().GetContext("multiplayer:campaign"));
    }

    /// Reject malformed private receipts before interpreting any inventory data.
    void TestEquipment()
    {
        Equipment kit;
        Buffer body = {};
        const auto valid = [&]
        {
            Write(body, 0, kit);
            REQUIRE(!Validate(Kind::Equipment, Bytes(body).first(sizeof(kit) - 1)));
            REQUIRE(!Validate(Kind::Equipment, Bytes(body).first(sizeof(kit) + 1)));
            return Validate(Kind::Equipment, Bytes(body).first(sizeof(kit)));
        };
        REQUIRE(!valid());
        kit.Attempt = 5;
        REQUIRE(valid());
        kit.Flags = Equipment::Recovering;
        REQUIRE(!valid());
        kit.Flags = 0;
        for (unsigned i = 0; i < 32; ++i)
        {
            kit.Weapons = 1u << i;
            kit.Selected = i + 1;
            REQUIRE(valid() == (i < Equipment::WeaponCount));
            kit.Flags = Equipment::Recovering;
            REQUIRE(valid() == (i < Equipment::WeaponCount));
            kit.Flags |= Equipment::Saved;
            REQUIRE(!valid());
            kit.Flags = 0;
            kit.Fitted = kit.Weapons;
            REQUIRE(!valid());
            kit.Owned = kit.Fitted;
            REQUIRE(valid() == (i < Equipment::WeaponCount));
            kit.Fitted = kit.Owned = 0;
        }
        kit.Selected = 0;
        kit.Weapons = 0;
        for (unsigned i = 0; i < Equipment::WeaponCount; ++i)
        {
            kit.Loaded[i] = 3;
            REQUIRE(!valid());
            kit.Loaded[i] = 0;
            kit.Alternate[i] = 1;
            REQUIRE(!valid());
            kit.Alternate[i] = 0;
        }
        for (unsigned i = 0; i < 256; ++i)
        {
            kit.Selected = static_cast<std::uint8_t>(i);
            REQUIRE(valid() == (i == 0));
            kit.Selected = 0;
            kit.Packs = static_cast<std::uint8_t>(i);
            REQUIRE(valid() == (i <= 3));
            kit.Packs = 0;
            kit.Flags = static_cast<std::uint8_t>(i);
            REQUIRE(valid() == (i <= 8));
            kit.Flags = 0;
        }
        kit.Press = UINT32_MAX;
        REQUIRE(!valid());
        kit.Flags = Equipment::Confirmed;
        REQUIRE(valid());
    }

    /// Check authorized placement, expiry and mission changes through both real transports.
    /// @param dedicated Whether route zero is only a simulation anchor.
    void TestCorrections(bool dedicated)
    {
        auto host = std::make_unique<Node>(Image);
        auto guest = std::make_unique<Node>(Image);
        REQUIRE(dedicated ? host->Campaign.StartDedicated(Loopback, 0, "Server") : host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
        REQUIRE(guest->Campaign.Start(Role::Guest, Loopback, host->Campaign.GetRoom().Port, "One"));
        auto local = Pose();
        auto remote = Pose();
        std::uint64_t now = 0;
        const auto advance = [&](unsigned ticks)
        {
            for (unsigned tick = 0; tick < ticks; ++tick)
            {
                now += 34;
                Tick(*host, now, local);
                Tick(*guest, now, remote);
            }
        };
        advance(20);
        REQUIRE(host->Campaign.GetPlayer(1));
        auto& server = host->Campaign;
        auto& client = guest->Campaign;
        REQUIRE(!client.Deploy(1, {}, 0));
        REQUIRE(!server.Deploy(0, {}, 0));
        REQUIRE(!server.Deploy(2, {}, 0));
        REQUIRE(!server.Deploy(Unassigned, {}, 0));
        REQUIRE(!server.Deploy(1, {}, 0));
        REQUIRE(!server.NeedsSpawn(1));
        const std::array<std::uint8_t, 3> baseline = { 9, 2, 1 };
        REQUIRE(server.Send(1, Stream::Mission, baseline));
        advance(5);
        REQUIRE(server.NeedsSpawn(1));
        REQUIRE(!server.Deploy(1, { std::numeric_limits<float>::infinity(), 0, 0 }, 0));
        REQUIRE(!server.Deploy(1, {}, 181));
        REQUIRE(server.Deploy(1, {}, 30.f));
        server.SetHealth(1, 1050.f);
        server.SetHealth(1, std::numeric_limits<float>::quiet_NaN());
        server.SetHealth(1, -1.f);
        server.SetHealth(1, 1201.f);
        client.SetHealth(1, 0);
        remote.Feet[0] = 110;
        remote.Waiting = remote.Unit + 1;
        remote.Weapon = 16;
        remote.Stance = Player::Firing;
        protocol::Controls pad;
        pad.Forward = 1.f;
        client.SetControls(pad);
        advance(5);
        REQUIRE(!server.GetControls(1));
        REQUIRE(server.GetPlayer(1)->Feet == Vector{} && !server.GetPlayer(1)->Weapon);
        REQUIRE(client.GetFeedback() && client.GetFeedback()->Health == 1050.f && !client.GetFeedback()->Flags);

        // The title can still own the camera while a guest is receiving the mission.
        // Retire both streams during this interval without admitting a single input.
        std::array<std::uint8_t, 42> item = {};
        item[4] = static_cast<std::uint8_t>(Operation::Item);
        item[7] = 1;
        std::array<std::uint8_t, 60> gunshot = {};
        gunshot[7] = 1;
        for (unsigned batch = 0; batch < 3; ++batch)
        {
            for (unsigned i = 0; i < 20; ++i)
            {
                item[10] = gunshot[10] = batch * 20 + i;
                REQUIRE(server.Send(1, Stream::World, item));
                REQUIRE(server.Send(1, Stream::Shots, gunshot));
            }
            advance(5);
            for (unsigned i = 0; i < 20; ++i)
            {
                REQUIRE(client.Receive(0, Stream::World, item) == item.size() && item[10] == batch * 20 + i);
                REQUIRE(client.Receive(0, Stream::Shots, gunshot) == gunshot.size() && gunshot[10] == batch * 20 + i);
            }
            REQUIRE(!server.GetControls(1) && server.GetPlayer(1)->Feet == Vector{});
        }
        const auto start = client.TakeCorrection();
        REQUIRE(start && start->Placement == 1 && start->Point == Vector{} && start->Yaw == 30);
        REQUIRE(!client.TakeCorrection() && !server.TakeCorrection());
        client.Corrected(*start);
        advance(4);
        REQUIRE(server.GetControls(1) && server.GetControls(1)->Forward == 1);
        REQUIRE(server.GetPlayer(1)->Feet == Vector{});
        const auto correction = client.TakeCorrection();
        REQUIRE(correction && !correction->Placement && correction->Point[0] == -110);
        using protocol::Action;
        for (unsigned i = 0; i <= 255; ++i)
        {
            const auto key = static_cast<Action>(i);
            Buffer wire = {};
            for (const auto weapon : { std::uint8_t(0), std::uint8_t(1) })
            {
                const bool armed = key == Action::Fire || key == Action::Reload || key == Action::Launch || key == Action::Secondary;
                protocol::Press press = { 2, 3, 1, key, weapon };
                Write(wire, 0, press);
                const auto payload = Bytes(wire).first(sizeof(press));
                REQUIRE(Validate(Kind::Press, payload) == (i < static_cast<unsigned>(Action::Count) && armed == bool(weapon)));
                REQUIRE(!Validate(Kind::Press, payload.first(sizeof(press) - 1)));
                REQUIRE(!Validate(Kind::Press, Bytes(wire).first(sizeof(press) + 1)));
                wire[11] = 1;
                REQUIRE(!Validate(Kind::Press, payload));
            }
        }
        REQUIRE(!server.RequestAction(Action::Fire, 1));
        REQUIRE(!client.RequestAction(Action::Count));
        REQUIRE(!client.RequestAction(Action::Fire));
        REQUIRE(!client.RequestAction(Action::Treat, 1));
        REQUIRE(!client.RequestAction(Action::Throw, 2));
        REQUIRE(!client.RequestAction(Action::Launch));
        REQUIRE(!client.RequestAction(Action::Secondary));
        REQUIRE(!client.RequestAction(Action::Reload));
        REQUIRE(!client.TakeAction(1, Action::Fire));
        REQUIRE(!server.TakeAction(Unassigned, Action::Fire));
        REQUIRE(!server.TakeAction(1, Action::Count));
        pad.Weapon = 1;
        client.SetControls(pad);
        Player placed = local;
        placed.Weapon = 1;
        // A guest's predicted crossing has no authority. Only the server can
        // confirm the gate, and returning to the near side clears it.
        REQUIRE(!server.GetPlayer(1)->Waiting);
        placed.Waiting = placed.Unit + 1;
        server.Resolve(1, placed);
        advance(3);
        REQUIRE(client.GetFeedback() && client.GetFeedback()->WaitingUnit() == placed.Unit + 1);
        placed.Waiting = 0;
        server.Resolve(1, placed);
        advance(3);
        REQUIRE(client.GetFeedback() && !client.GetFeedback()->WaitingUnit());
        const ItemInput claim = { .Key = 20, .Ticket = 31, .Verb = ItemAction::Recover, .Category = 2, .Variant = 3 };
        ItemInput input;
        REQUIRE(!server.RequestItem(claim));
        REQUIRE(!client.TakeItem(1, input));
        REQUIRE(!client.RequestItem({ .Key = 1, .Ticket = 32, .Verb = ItemAction::Confirm }));
        REQUIRE(!client.RequestItem({ .Ticket = 32, .Verb = ItemAction::Drop, .Category = 3 }));
        REQUIRE(client.RequestItem(claim));
        REQUIRE(client.RequestItem({ .Ticket = 31, .Verb = ItemAction::Cancel }));
        advance(2);
        REQUIRE(!server.TakeItem(Unassigned, input) && !server.TakeItem(2, input));
        REQUIRE(server.TakeItem(1, input));
        REQUIRE(input.Key == 20 && input.Placement == 1 && input.Unit == local.Unit && input.Attempt && input.Ticket == 31);
        Buffer raw = {};
        Write(raw, 0, input);
        for (std::size_t n = 0; n < raw.size(); ++n)
            REQUIRE(Validate(Kind::Item, Bytes(raw).first(n)) == (n == sizeof(ItemInput)));
        REQUIRE(server.TakeItem(1, input));
        REQUIRE(input.Ticket == 31 && !input.Key && input.Verb == ItemAction::Cancel);
        REQUIRE(!server.TakeItem(1, input));
        // A reliable command may arrive one frame later than the last usable
        // pad sample. Braking must not discard an otherwise live interaction.
        for (const auto verb : { ItemAction::Recover, ItemAction::Take, ItemAction::Drop })
        {
            auto delayed = claim;
            delayed.Verb = verb;
            delayed.Ticket += 10 + static_cast<unsigned>(verb);
            if (verb == ItemAction::Drop)
                delayed.Key = 0;
            REQUIRE(client.RequestItem(delayed));
            advance(2);
            now += 167;
            Tick(*host, now, local);
            REQUIRE(!server.GetControls(1));
            REQUIRE(!server.TakeItem(1, input));
            advance(3);
            REQUIRE(server.GetControls(1));
            REQUIRE(server.TakeItem(1, input) && input.Ticket == delayed.Ticket && input.Verb == verb);
            REQUIRE(!server.TakeItem(1, input));
        }
        // A receipt releases an existing reservation even during a datagram gap.
        REQUIRE(client.RequestItem({ .Ticket = 45, .Verb = ItemAction::Cancel }));
        advance(2);
        now += 167;
        Tick(*host, now, local);
        REQUIRE(!server.GetControls(1));
        REQUIRE(server.TakeItem(1, input) && input.Verb == ItemAction::Cancel && input.Ticket == 45);
        advance(3);

        REQUIRE(!client.CanPredictFire(0) && !server.CanPredictFire(0));
        Equipment issue;
        issue.Weapons = issue.Selected = 1;
        issue.Loaded[0] = 12;
        issue.Loose[0] = 24;
        REQUIRE(!client.PublishEquipment(1, issue) && !server.PublishEquipment(0, issue));
        REQUIRE(!server.PublishEquipment(Unassigned, issue));
        REQUIRE(server.PublishEquipment(1, issue));
        REQUIRE(server.PublishEquipment(1, issue, true));
        advance(2);
        REQUIRE(client.EquipmentForLoad() && client.EquipmentForLoad(true));
        REQUIRE(!server.EquipmentForLoad());
        REQUIRE(client.EquipmentForPlay() && client.EquipmentForPlay()->Loaded[0] == 12);
        REQUIRE(client.CanPredictFire(0) && !client.CanPredictFire(1) && !client.CanPredictFire(UINT32_MAX));
        issue.Flags = Equipment::Recovering;
        REQUIRE(server.PublishEquipment(1, issue));
        advance(2);
        REQUIRE(!client.CanPredictFire(0));
        REQUIRE(client.EquipmentForPlay() && client.EquipmentForPlay()->Loaded[0] == 12);
        REQUIRE(client.EquipmentForLoad(true)->Flags == Equipment::Saved);
        issue.Flags = 0;
        REQUIRE(server.PublishEquipment(1, issue));
        advance(2);
        REQUIRE(client.CanPredictFire(0));
        REQUIRE(client.RequestAction(Action::Fire, 1));
        REQUIRE(!client.EquipmentForPlay());
        REQUIRE(client.RequestAction(Action::Fire, 1));
        const auto prior = pad;
        pad.Pitch += 8.f;
        client.SetControls(pad);
        advance(3);
        REQUIRE(!server.TakeAction(1, Action::Strike));
        REQUIRE(!server.PublishEquipment(1, issue));
        protocol::Controls aim;
        REQUIRE(server.TakeAction(1, Action::Fire, &aim));
        REQUIRE(aim.Pitch == prior.Pitch && server.GetControls(1)->Pitch == pad.Pitch);
        REQUIRE(!server.TakeAction(1, Action::Fire));
        --issue.Loaded[0];
        REQUIRE(server.PublishEquipment(1, issue));
        advance(2);
        REQUIRE(client.EquipmentForPlay() && client.EquipmentForPlay()->Loaded[0] == 11);
        REQUIRE(client.EquipmentForLoad(true)->Loaded[0] == 12);
        // Two consecutive wipes. The old restored attempt now has one fewer
        // round. An early Continue must take the original checkpoint again.
        REQUIRE(!client.EquipmentForSpawn(false));
        issue.Flags = Equipment::Restored;
        REQUIRE(server.PublishEquipment(1, issue));
        advance(2);
        REQUIRE(client.EquipmentForSpawn(false) && client.EquipmentForSpawn(false)->Loaded[0] == 11);
        REQUIRE(client.EquipmentForSpawn(true) && client.EquipmentForSpawn(true)->Loaded[0] == 12);
        REQUIRE(client.RequestAction(Action::Fire, 2));
        advance(2);
        REQUIRE(!server.TakeAction(1, Action::Fire));
        REQUIRE(client.RequestAction(Action::Reload, 1));
        advance(7);
        REQUIRE(!server.TakeAction(1, Action::Reload));
        pad.Buttons = protocol::Controls::Menu;
        client.SetControls(pad);
        REQUIRE(!client.RequestAction(Action::Treat));
        advance(2);
        pad.Buttons = 0;
        client.SetControls(pad);
        advance(3);
        REQUIRE(client.RequestAction(Action::Treat));
        REQUIRE(client.RequestItem(claim));
        advance(2);
        // Input expiry brakes the body without deleting its pose.
        now += 500;
        Tick(*host, now, local);
        REQUIRE(!server.GetControls(1) && server.GetPlayer(1));
        REQUIRE(!server.TakeAction(1, Action::Treat));
        REQUIRE(!server.TakeItem(1, input));
        advance(4);
        REQUIRE(client.RequestItem(claim));
        advance(2);
        REQUIRE(server.Deploy(1, remote.Feet, -30));
        REQUIRE(!server.TakeItem(1, input));
        REQUIRE(!server.GetControls(1));
        advance(4);
        auto relocated = client.TakeCorrection();
        REQUIRE(relocated && relocated->Placement == 2 && relocated->Point[0] == 110);
        client.Corrected(*relocated);
        advance(4);
        REQUIRE(server.GetControls(1));
        if (!dedicated)
        {
            // Death before the first reply at a new seat must still acknowledge
            // that placement. A heal alone cannot wake a downed participant.
            REQUIRE(server.Deploy(1, remote.Feet, 45));
            server.SetHealth(1, 0);
            server.SetHealth(1, 100);
            advance(5);
            REQUIRE(client.GetFeedback() && client.GetFeedback()->Placement == 3 && client.GetFeedback()->Down());
            REQUIRE(!client.TakeCorrection());
            remote.Down = 1;
            advance(4);
            REQUIRE(!server.GetControls(1) && server.GetPlayer(1)->Down);
            server.AllowRevival(1, 0, true);
            REQUIRE(server.Deploy(1, remote.Feet, -45));
            server.SetHealth(1, 1200);
            advance(4);
            REQUIRE(client.GetFeedback() && (client.GetFeedback()->Flags & Feedback::Checkpoint) && client.GetFeedback()->Health == 1200);
            relocated = client.TakeCorrection();
            REQUIRE(relocated && relocated->Placement == 4 && relocated->Yaw == -45);
            client.Corrected(*relocated);
        }
        ++remote.Load;
        remote.Feet = {};
        remote.Down = 1;
        advance(10);
        REQUIRE(!server.GetControls(1));
        REQUIRE(!server.GetPlayer(1)->Down && server.GetPlayer(1)->Feet[0] == 110 && server.GetPlacement(1) == (dedicated ? 2u : 4u));
        remote = {};
        advance(4);
        REQUIRE(server.GetPlayer(1)->Ready && server.GetPlayer(1)->Feet[0] == 110);
        // Only a real server retry clears the old placement and admission.
        ++local.Load;
        remote = Pose();
        advance(10);
        REQUIRE(!server.GetPlacement(1) && !server.GetControls(1));
        REQUIRE(!client.CanPredictFire(0));
        REQUIRE(server.GetPlayer(1)->Joining == 2 && server.GetPlayer(1)->Feet == Vector{});
        REQUIRE(!client.TakeCorrection());
        remote.Unit = 2;
        advance(3);
        REQUIRE(server.GetPlayer(1)->Unit == 1);
        remote.Unit = 1;
        ++remote.Difficulty;
        advance(3);
        REQUIRE(server.GetPlayer(1)->Difficulty == local.Difficulty);
    }

    /// Verify admission, the final receipt bit and recovery after the first guest leaves.
    /// @param dedicated Reserve route zero for the simulation only.
    void TestAdmission(bool dedicated)
    {
        auto host = std::make_unique<Node>(Image);
        REQUIRE(dedicated ? host->Campaign.StartDedicated(Loopback, 0, "Server") : host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
        const auto room = host->Campaign.GetRoom();
        const auto last = room.RouteLimit() - 1;
        const auto members = dedicated ? 510 : 255;
        REQUIRE(room.Playable() == members && room.FirstPlayer() == dedicated);
        std::vector<std::unique_ptr<Node>> guests(room.RouteLimit());
        for (auto& guest : guests)
        {
            guest = std::make_unique<Node>(Image);
            REQUIRE(guest->Campaign.Start(Role::Guest, Loopback, host->Campaign.GetRoom().Port, "Peer"));
            Exchange(*host, *guest, 1);
        }
        Tick(*host, 2, {});
        for (auto& guest : guests)
            Tick(*guest, 3, {});
        REQUIRE(host->Campaign.GetRoom().Members == members && guests.back()->Campaign.GetRoom().Error == JoinError::Full);
        const std::array<std::uint8_t, 2> data = { 9, 7 };
        REQUIRE(host->Campaign.Publish(PauseChannel, data));
        for (int i = 0; i < last; ++i)
        {
            Exchange(*host, *guests[i], 40);
            auto& session = guests[i]->Campaign;
            REQUIRE(session.GetRoom().Local == i + 1 && session.GetRoom().Members == members);
            REQUIRE(session.GetParticipant(last) == host->Campaign.GetParticipant(last));
            REQUIRE(std::ranges::equal(session.GetValue(PauseChannel), data));
        }
        guests.front()->Campaign.Stop();
        Tick(*host, 44, {});
        Tick(*guests.back(), 510, {});
        Tick(*host, 511, {});
        Exchange(*host, *guests.back(), 512);
        REQUIRE(guests.back()->Campaign.GetRoom().Error == JoinError::None && guests.back()->Campaign.GetRoom().Local == 1);
        host->Campaign.Stop();
        Tick(*guests.back(), 514, {});
        REQUIRE(guests.back()->Campaign.GetRoom().Local == Unassigned);
    }

    /// Only the stalled guest reconnects. Its room membership survives, but its old packets do not.
    void TestWorldReconnect()
    {
        auto host = std::make_unique<Node>(Image);
        auto stalled = std::make_unique<Node>(Image);
        auto active = std::make_unique<Node>(Image);
        auto& server = host->Campaign;
        REQUIRE(server.Start(Role::Host, Loopback, 0, "Host"));
        REQUIRE(stalled->Campaign.Start(Role::Guest, Loopback, server.GetRoom().Port, "Delayed"));
        Exchange(*host, *stalled, 1);
        REQUIRE(active->Campaign.Start(Role::Guest, Loopback, server.GetRoom().Port, "Active"));
        Exchange(*host, *active, 2);
        const auto previous = server.GetParticipant(1);
        const auto member = server.GetMember(1);
        const auto unaffected = server.GetParticipant(2);
        REQUIRE(previous && member.ID && unaffected);
        std::array<std::uint8_t, 42> event = {};
        event[4] = static_cast<std::uint8_t>(Operation::Death);
        for (unsigned i = 0; i < session::RecordQueue<Kind::World>::Depth; ++i)
            REQUIRE(server.Send(1, Stream::World, event));
        REQUIRE(!server.Send(1, Stream::World, event));
        Exchange(*host, *stalled, 30);
        REQUIRE(!server.GetParticipant(1) && stalled->Campaign.GetRoom().Local == Unassigned);
        Exchange(*host, *active, 100);
        REQUIRE(server.GetParticipant(2) == unaffected && active->Campaign.GetRoom().Local == 2);
        Exchange(*host, *stalled, 600);
        REQUIRE(server.GetParticipant(1) && server.GetParticipant(1) != previous);
        REQUIRE(server.GetMember(1).ID == member.ID);
        REQUIRE(stalled->Campaign.GetRoom().Local == 1 && server.GetRoom().Members == 7);
        REQUIRE(!stalled->Campaign.Receive(0, Stream::World, event));
        event[10] = 73;
        REQUIRE(server.Send(1, Stream::World, event));
        Exchange(*host, *stalled, 675);
        event.fill(0);
        REQUIRE(stalled->Campaign.Receive(0, Stream::World, event) == event.size() && event[10] == 73);
    }

    /// Only accepted host edits survive a restart. Guests and session overrides leave the profile alone.
    void TestRulePreferences()
    {
        using campaign::RoomSettings;
        auto host = std::make_unique<Node>(Image);
        auto guest = std::make_unique<Node>(Image);
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
        const auto port = host->Campaign.GetRoom().Port;
        REQUIRE(guest->Campaign.Start(Role::Guest, Loopback, port, "Guest"));
        const auto path = std::filesystem::temp_directory_path() / ("bmultiplayer-rules-" + std::to_string(port) + ".json");
        REQUIRE(!std::filesystem::exists(path));
        ServerRules saved = { RuleMode::On, ServerRules::Health | ServerRules::Weapons, RuleMode::Off, 2, 13, 8, true, ServerRules::NoRegroup, 35 };
        {
            RoomSettings settings(path);
            settings.Update(host->Campaign);
            REQUIRE(settings.Get() == ServerRules{});
            REQUIRE(settings.Set(host->Campaign, saved));
            settings.Save();
            REQUIRE(std::filesystem::is_regular_file(path));
        }
        {
            RoomSettings restored(path);
            restored.Update(host->Campaign);
            REQUIRE(restored.Get() == saved && ServerRules::Decode(host->Campaign.GetValue(ServerRules::Channel)) == saved);
            REQUIRE(restored.Publish(host->Campaign, ServerRules{}));
            REQUIRE(restored.GetDefaults() == saved);
            REQUIRE(!restored.Set(guest->Campaign, ServerRules{}));
        }
        {
            RoomSettings again(path);
            REQUIRE(again.GetDefaults() == saved);
            saved.RegroupDelay = 750;
            saved.RespawnHealth = 100;
            REQUIRE(again.Set(host->Campaign, saved));
        }
        REQUIRE(RoomSettings(path).GetDefaults() == saved);
        REQUIRE(std::filesystem::remove(path));
    }

    /// Exercises real sockets, routed guests, replication and timeouts.
    void TestRoom()
    {
        auto host = std::make_unique<Node>(Image);
        auto first = std::make_unique<Node>(Image);
        auto second = std::make_unique<Node>(Image);
        REQUIRE(!host->Campaign.Start(Role::Guest, "10.0.257.2", DefaultPort, "bad"));
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, 0, "Host"));
        const auto port = host->Campaign.GetRoom().Port;
        REQUIRE(port && !first->Campaign.Start(Role::Host, Loopback, port, "duplicate"));
        REQUIRE(first->Campaign.Start(Role::Guest, Loopback, port, " sEcOnD "));
        REQUIRE(second->Campaign.Start(Role::Guest, Loopback, port, "Second"));
        std::uint64_t now = 0;
        auto pose = Pose();
        pose.SampleTime = 12345;
        const auto advance = [&]
        {
            now += 34;
            for (auto* client : { first.get(), second.get() })
            {
                Tick(*client, now, pose);
                if (const auto step = client->Campaign.TakeCorrection())
                    client->Campaign.Corrected(*step);
            }
            Tick(*host, now, pose);
        };
        for (int i = 0; i < 20; ++i)
            advance();
        REQUIRE(first->Campaign.GetRoom().Local == 1 && second->Campaign.GetRoom().Local == 2);
        REQUIRE(second->Campaign.GetRoom().Members == 7 && first->Campaign.GetRoom().Members == 7);
        REQUIRE(host->Campaign.GetParticipant(0) != 0 && host->Campaign.GetParticipant(0) == first->Campaign.GetParticipant(0));
        REQUIRE(first->Campaign.GetParticipant(1) != 0 && second->Campaign.GetParticipant(1) == first->Campaign.GetParticipant(1));
        REQUIRE(host->Campaign.GetParticipant(3) == 0 && !host->Campaign.GetParticipant(Unassigned));
        REQUIRE(first->Campaign.GetPlayer(2) && std::string_view(first->Campaign.GetPlayer(2)->Name.data()) == "Second");
        ui::Callsigns names;
        names.Update(first->Campaign);
        REQUIRE(names.Get(0) == "HOST" && names.Get(1) == "SECOND [1]" && names.Get(2) == "SECOND [2]");
        REQUIRE(names.Get(1, true) == "SECOND [1]  PAUSED" && names.Get(0, true) == "HOST  PAUSED");
        REQUIRE(ui::Caption(" [] ") == "PLAYER" && ui::Caption("alpha") == "ALPHA");
        REQUIRE(!host->Campaign.GetPath(0) && !first->Campaign.GetPath(1) && !host->Campaign.GetPath(3));
        const std::array<std::uint8_t, 1> baseline = { 1 };
        REQUIRE(host->Campaign.Send(1, Stream::Mission, baseline));
        REQUIRE(host->Campaign.Send(2, Stream::Mission, baseline));
        for (int i = 0; i < 8; ++i)
            advance();
        REQUIRE(host->Campaign.Deploy(1, {}, 0));
        host->Campaign.SetHealth(1, 1200);
        REQUIRE(host->Campaign.Deploy(2, {}, 0));
        host->Campaign.SetHealth(2, 1200);
        for (unsigned i = 1; i <= 68; ++i)
        {
            pose.Feet[0] = static_cast<float>(i) * .125f;
            host->Campaign.Resolve(1, pose);
            advance();
        }
        // A client cannot set a partner's playback clock. Both the local
        // host and the relayed guest are stamped on the server's schedule.
        for (const auto slot : { 0, 1 })
        {
            const auto* body = second->Campaign.GetPlayer(slot);
            REQUIRE(body && body->SampleTime && body->SampleTime % 34 == 0);
            REQUIRE(body->SampleTime < now && now - body->SampleTime <= 4 * 34);
        }
        const auto* path = host->Campaign.GetPath(1);
        REQUIRE(path && path->End - path->First == path->Points.size());
        REQUIRE(path->Points[path->First % path->Points.size()][0] == .625f);
        REQUIRE(path->Points[(path->End - 1) % path->Points.size()][0] == 8.5f);
        first->Campaign.SetHealth(2, 0);
        host->Campaign.SetHealth(0, 0);
        host->Campaign.SetHealth(Unassigned, 0);
        REQUIRE(!host->Campaign.GetPlayer(2)->Down && !host->Campaign.GetPlayer(0)->Down);
        host->Campaign.SetHealth(1, 0);
        REQUIRE(host->Campaign.GetPlayer(1)->Down && path->First == path->End);
        first->Campaign.AllowRevival(1, 0, false);
        host->Campaign.AllowRevival(1, 1, false);
        host->Campaign.AllowRevival(2, 0, false);
        advance();
        REQUIRE(host->Campaign.Rescuer(1) == Unassigned && !host->Campaign.Deploy(1, {}, 0));
        host->Campaign.AllowRevival(1, 2, false);
        REQUIRE(host->Campaign.Rescuer(1) == 2);
        host->Campaign.SetHealth(2, 0);
        REQUIRE(host->Campaign.Rescuer(1) == Unassigned && !host->Campaign.Deploy(1, {}, 0));
        host->Campaign.AllowRevival(1, 0, false);
        REQUIRE(host->Campaign.Deploy(1, pose.Feet, 0));
        host->Campaign.SetHealth(1, 1200);
        host->Campaign.Resolve(1, pose);
        REQUIRE(!host->Campaign.GetPlayer(1)->Down && path->First + 1 == path->End);
        host->Campaign.AllowRevival(2, 0, false);
        REQUIRE(host->Campaign.Deploy(2, {}, 0));
        host->Campaign.SetHealth(2, 1200);
        advance();
        advance();
        REQUIRE(!first->Campaign.GetPlayer(2)->Down);
        std::array<std::uint8_t, 3> rules = { 9, 8, 7 };
        REQUIRE(!host->Campaign.Publish(9, rules) && !first->Campaign.Publish(PauseChannel, rules));
        REQUIRE(host->Campaign.Publish(AreaSequence::Channel(1), rules));
        REQUIRE(host->Campaign.Publish(AreaSequence::Channel(2), rules));
        REQUIRE(host->Campaign.Publish(FlowChannel, rules));
        REQUIRE(host->Campaign.Publish(GrenadeChannel, rules));
        REQUIRE(host->Campaign.Publish(LoadoutChannel, rules));
        REQUIRE(host->Campaign.Publish(PauseChannel, rules));
        for (std::uint8_t multiple = 1; multiple <= ServerRules::PopulationLimit; ++multiple)
        {
            campaign::SpawnRate rate;
            unsigned actors = 0;
            for (unsigned i = 0; i < ServerRules::Unit; ++i)
                actors += rate.Take(multiple, false);
            REQUIRE(actors == multiple);
            REQUIRE(rate.Take(multiple, true) >= 1);
        }
        constexpr auto Extra = campaign::ReinforcementKey({ 88, 17 }, 42);
        REQUIRE(campaign::IsReinforcement(Extra) && !IsPartner(Extra));
        REQUIRE(!campaign::IsReinforcement(PartnerKey(0)));
        REQUIRE(campaign::ReinforcementKey({ 88, 17 }, 43) != Extra);
        REQUIRE(campaign::ReinforcementKey({ 89, 17 }, 42) != Extra);
        campaign::RoomSettings authority, follower;
        ServerRules settings{ RuleMode::Off, ServerRules::Weapons | ServerRules::Health, RuleMode::On };
        REQUIRE(!settings.IsExclusive(1) && settings.IsExclusive(2) && settings.IsExclusive(0) && !settings.IsExclusive(3) && !settings.IsExclusive(4));
        REQUIRE(!ServerRules::Decode({}));
        constexpr std::array<std::uint8_t, 4> Previous = { 1, 1, ServerRules::Weapons | ServerRules::Health, 2 };
        REQUIRE(ServerRules::Decode(Previous) == settings);
        REQUIRE(authority.Set(host->Campaign, settings));
        REQUIRE(std::ranges::equal(host->Campaign.GetValue(ServerRules::Channel), Previous));
        REQUIRE(!settings.FriendlyFire && ServerRules::Scale(settings.EnemyDamage) == 1.f);
        REQUIRE(authority.RespawnPercent() == 100);
        settings.RespawnHealth = 35;
        REQUIRE(authority.Set(host->Campaign, settings));
        REQUIRE(ServerRules::Decode(host->Campaign.GetValue(ServerRules::Channel)) == settings);
        REQUIRE(authority.RespawnPercent() == 35);
        for (unsigned percent = 0; percent <= 255; ++percent)
        {
            auto changed = settings;
            changed.RespawnHealth = static_cast<std::uint8_t>(percent);
            REQUIRE((ServerRules::Decode(changed.Encode()) == changed) == (percent && percent <= 100));
        }
        constexpr std::array<std::uint8_t, 10> Prior = { 3, 1, ServerRules::Weapons | ServerRules::Health, 2, 4, 4, 4, 0, 0xEE, 2 };
        const auto legacy = ServerRules::Decode(Prior);
        REQUIRE(legacy && legacy->RespawnHealth == 100 && legacy->RegroupDelay == 750);
        settings.EnemyDamage = 3;
        settings.EnemyHealth = 11;
        settings.EnemyCount = 9;
        settings.FriendlyFire = true;
        REQUIRE(ServerRules::Decode(settings.Encode()) == settings);
        REQUIRE(ServerRules::Scale(settings.EnemyHealth) == 2.75f);
        for (unsigned i = 4; i < 7; ++i)
        {
            auto malformed = settings.Encode();
            malformed[i] = 0;
            REQUIRE(!ServerRules::Decode(malformed));
            malformed[i] = 1 + (i == 6 ? ServerRules::PopulationLimit : ServerRules::Maximum);
            REQUIRE(!ServerRules::Decode(malformed));
        }
        const auto encoded = settings.Encode();
        for (unsigned size = 1; size < encoded.size(); ++size)
            REQUIRE(!ServerRules::Decode(Bytes(encoded).first(size)));
        for (const auto delay : { 0, 1, 999, 1000, 60000, 65535 })
        {
            settings.RegroupDelay = static_cast<std::uint16_t>(delay);
            REQUIRE(ServerRules::Decode(settings.Encode()) == settings);
        }
        settings.RegroupDelay = 60001;
        REQUIRE(!ServerRules::Decode(settings.Encode()));
        REQUIRE(!authority.Set(host->Campaign, settings));
        settings.RegroupDelay = 750;
        for (unsigned i = 0; i < 8; ++i)
        {
            auto malformed = settings.Encode();
            malformed[i] = 0xFF;
            REQUIRE(!ServerRules::Decode(malformed));
        }
        REQUIRE(authority.Set(host->Campaign, settings));
        REQUIRE(!follower.Set(first->Campaign, settings));
        REQUIRE(!first->Campaign.Publish(ServerRules::Channel, settings.Encode()));
        pose.Weapon = 5;
        host->Campaign.Resolve(1, pose);
        using Arms = std::array<std::uint8_t, ArmsSize>;
        campaign::ArmSample sample;
        REQUIRE(sample.Encode(pose, {}, now));
        const auto rejected = [&](const campaign::ArmSample& invalid)
        {
            REQUIRE(first->Campaign.Send(0, Stream::Arms, std::bit_cast<Arms>(invalid)));
            for (unsigned i = 0; i < 4; ++i)
                advance();
            REQUIRE(!host->Campaign.Receive(1, Stream::Arms, {}));
            REQUIRE(!second->Campaign.Receive(1, Stream::Arms, {}));
        };
        auto wrong = sample;
        ++wrong.Weapon;
        rejected(wrong);
        wrong = sample;
        ++wrong.Unit;
        rejected(wrong);
        wrong = sample;
        ++wrong.Load;
        rejected(wrong);
        wrong = sample;
        wrong.View.Up = wrong.View.Forward;
        rejected(wrong);
        wrong = sample;
        wrong.Support.Basis.Up = wrong.Support.Basis.Forward;
        rejected(wrong);
        wrong = sample;
        wrong.Gun.Position[0] = 32767;
        rejected(wrong);
        wrong = sample;
        wrong.Flags = 0xFF;
        rejected(wrong);

        std::vector<std::uint8_t> mission(3301, 46);
        mission[2200] = 5;
        REQUIRE(host->Campaign.Send(1, Stream::Mission, mission));
        REQUIRE(!first->Campaign.Send(0, Stream::Mission, mission));
        std::array<std::uint8_t, NPCSize * NPCCount> npc = {};
        npc[3] = 9;
        npc[npc.size() - NPCSize] = 77;
        REQUIRE(!host->Campaign.Send(2, Stream::NPC, std::array<std::uint8_t, NPCSize*(NPCCount + 1)>{}));
        REQUIRE(host->Campaign.Send(2, Stream::NPC, npc));
        std::array<std::uint8_t, 42> event = {};
        event[4] = 2;
        REQUIRE(!first->Campaign.Send(2, Stream::World, event));
        REQUIRE(!first->Campaign.Send(0, Stream::World, event));
        REQUIRE(host->Campaign.Send(1, Stream::World, event));
        const auto arms = std::bit_cast<Arms>(sample);
        REQUIRE(!first->Campaign.Send(2, Stream::Arms, Bytes(arms).subspan(1)));
        REQUIRE(!first->Campaign.Send(2, Stream::Arms, arms));
        REQUIRE(!first->Campaign.Send(2, Stream::Shots, event));
        REQUIRE(first->Campaign.Send(0, Stream::Arms, arms));
        REQUIRE(host->Campaign.Send(1, Stream::Arms, arms));
        for (int i = 0; i < 12; ++i)
            advance();
        REQUIRE(std::ranges::equal(first->Campaign.GetValue(PauseChannel), rules));
        REQUIRE(std::ranges::equal(second->Campaign.GetValue(AreaSequence::Channel(1)), rules));
        REQUIRE(std::ranges::equal(first->Campaign.GetValue(AreaSequence::Channel(2)), rules));
        REQUIRE(std::ranges::equal(first->Campaign.GetValue(FlowChannel), rules));
        REQUIRE(std::ranges::equal(second->Campaign.GetValue(GrenadeChannel), rules));
        REQUIRE(std::ranges::equal(first->Campaign.GetValue(LoadoutChannel), rules));
        REQUIRE(std::ranges::equal(second->Campaign.GetValue(PauseChannel), rules));
        follower.Update(first->Campaign);
        REQUIRE(follower.Get() == settings && follower.Unlimited() == false);
        REQUIRE(ServerRules::Decode(second->Campaign.GetValue(ServerRules::Channel)) == settings);
        REQUIRE(follower.RespawnPercent() == 35);
        Buffer output = {};
        REQUIRE(second->Campaign.Receive(1, Stream::Arms, {}) == arms.size());
        REQUIRE(second->Campaign.Receive(1, Stream::Arms, output) == arms.size() && std::ranges::equal(arms, Bytes(output).first(ArmsSize)));
        REQUIRE(!second->Campaign.Receive(1, Stream::Arms, output));
        REQUIRE(host->Campaign.Receive(1, Stream::Arms, output) == arms.size() && std::ranges::equal(arms, Bytes(output).first(ArmsSize)));
        REQUIRE(first->Campaign.Receive(0, Stream::Arms, output) == arms.size() && std::ranges::equal(arms, Bytes(output).first(ArmsSize)));
        REQUIRE(!host->Campaign.Receive(1, Stream::World, output));
        REQUIRE(first->Campaign.Receive(0, Stream::World, output) == event.size() && output[4] == 2);
        REQUIRE(!second->Campaign.Receive(1, Stream::World, output));
        REQUIRE(second->Campaign.Receive(0, Stream::NPC, output) == npc.size());
        REQUIRE(std::ranges::equal(npc, Bytes(output).first(npc.size())));
        REQUIRE(first->Campaign.Receive(0, Stream::Mission, output) == mission.size());
        std::vector<std::uint8_t> copy(mission.size());
        REQUIRE(first->Campaign.Receive(0, Stream::Mission, copy) == mission.size() && copy == mission);
        REQUIRE(!first->Campaign.Receive(0, Stream::Mission, copy));
        REQUIRE(host->Campaign.Publish(PauseChannel, {}));
        for (unsigned i = 0; i < 8 && !second->Campaign.GetValue(PauseChannel).empty(); ++i)
            advance();
        REQUIRE(second->Campaign.GetValue(PauseChannel).empty());
        second->Campaign.Stop();
        for (unsigned i = 0; i < 8 && first->Campaign.GetRoom().Members != 3; ++i)
            advance();
        REQUIRE(!first->Campaign.GetPlayer(2) && first->Campaign.GetRoom().Members == 3);
        names.Update(first->Campaign);
        REQUIRE(names.Get(1) == "SECOND" && names.Get(2).empty() && names.Get(2, true).empty());
        // Only the host can still send. Even a fresh state immediately before
        // expiry must not cost a second timeout on the guest.
        const auto previousID = first->Campaign.GetParticipant(1);
        const auto member = host->Campaign.GetMember(1);
        REQUIRE(member.ID && !first->Campaign.GetMember(1).ID);
        Tick(*host, now + 14900, pose);
        Tick(*host, now + 15100, pose);
        REQUIRE(host->Campaign.GetRoom().Members == 1);
        Tick(*first, now + 15101, pose);
        REQUIRE(first->Campaign.GetRoom().Local == Unassigned);
        Tick(*host, now + 15102, pose);
        Exchange(*host, *first, now + 15700);
        REQUIRE(first->Campaign.GetRoom().Local == 1 && host->Campaign.GetRoom().Members == 3);
        REQUIRE(first->Campaign.GetParticipant(1) != previousID && host->Campaign.GetParticipant(1) == first->Campaign.GetParticipant(1));
        REQUIRE(host->Campaign.GetMember(1) == member);
        now += 15700;
        advance();
        Tick(*first, now + 1, pose); // Read the last host datagram before simulating silence.
        Tick(*first, now + 3000, pose);
        REQUIRE(!first->Campaign.GetPlayer(0));
        Tick(*first, now + 16000, pose);
        REQUIRE(first->Campaign.GetRoom().Local == Unassigned && first->Campaign.GetRoom().Members == 0);
        host->Campaign.Stop();
        REQUIRE(host->Campaign.Start(Role::Host, Loopback, port, "Again"));
        REQUIRE(host->Campaign.GetValue(PauseChannel).empty());
    }
}

/// @return Zero after all transport checks complete.
static int Run()
{
    using campaign::Magazine;
    Magazine shots;
    std::uint16_t rounds = 60;
    REQUIRE(!shots.Drive(Magazine::Encode(30) | 1, true, rounds) && rounds == 30);
    REQUIRE(shots.Drive(Magazine::Encode(29), false, rounds));
    --rounds;
    REQUIRE(!shots.Drive(Magazine::Encode(29), true, rounds));
    REQUIRE(shots.Drive(Magazine::Encode(0), false, rounds) && rounds == 1);
    --rounds;
    REQUIRE(!shots.Drive(Magazine::Encode(60), true, rounds) && !rounds);
    rounds = 60;
    REQUIRE(!shots.Drive(Magazine::Encode(60), true, rounds));
    REQUIRE(shots.Drive(Magazine::Encode(127), true, rounds) && rounds == 60);
    REQUIRE(!shots.Drive(1, false, rounds) && rounds == 60);
    TestCadence();
    TestWaves();
    TestWavePressure();
    TestWaveEntrances();
    TestEntry();
    TestMarkers();
    TestLoadouts();
    TestPlayerTrack();
    TestArmPose();
    TestArmContinuity();
    TestServerEye();
    TestRecoilPlayback();
    TestRecoilExtrema();
    TestFootwork();
    TestGrip();
    TestRescue();
    TestMission();
    TestShot();
    TestTransfers();
    TestWire();
    TestLaunch();
    TestRockets();
    TestAge();
    TestDelivery();
    TestPausedShots();
    TestAreaSequence();
    TestVolume();
    TestDestinations();
    TestDamageRecords();
    TestWorldWindow();
    TestWorldOverflow();
    TestWorldReconnect();
    TestPopulation();
    TestDiscovery();
    TestRevision();
    TestCompatibility();
    TestOperators();
    TestIsolation();
    TestEquipment();
    TestCorrections(false);
    TestCorrections(true);
    TestAdmission(false);
    TestAdmission(true);
    TestRulePreferences();
    TestRoom();
    return 0;
}

static const runner::tests::Suite Test(BRUNNER_TEST_NAME, Run);
