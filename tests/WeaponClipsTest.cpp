#include <multiplayer/campaign/SoldierMotion.hpp>
#include <multiplayer/campaign/WeaponClips.hpp>
#include <multiplayer/campaign/WeaponHold.hpp>
#include <runner/tests/Suite.hpp>

#include <foundry/black/FirstPersonFile.hpp>
#include <foundry/black/ResourceKey.hpp>

#include <multiplayer/campaign/JointTrack.hpp>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
    using namespace multiplayer::campaign;
    using Bytes = std::vector<std::byte>;
    using View = std::span<const std::byte>;

    /// @param condition Result of the assertion.
    /// @param line Location in this file.
    void Check(bool condition, int line)
    {
        if (!condition)
        {
            std::fprintf(stderr, "weapon clip check failed at line %d\n", line);
            throw runner::tests::Failure{};
        }
    }

#define REQUIRE(test) Check((test), __LINE__)

    /// @tparam T Complete serialized record.
    /// @param bytes Synthetic bundle.
    /// @param offset Target byte position.
    /// @param value Fixture record.
    template <typename T>
    void Put(Bytes& bytes, std::size_t offset, const T& value)
    {
        REQUIRE(offset <= bytes.size() && sizeof(T) <= bytes.size() - offset);
        std::memcpy(bytes.data() + offset, &value, sizeof(T));
    }

    /// Piecewise rotation and translation channels overlap by exactly one key.
    void Channels()
    {
        Bytes data(4 + 4 + 24 + 4 + 24 + 12);
        Put(data, 0, 0x201u);
        Put(data, 4, 0x203u);
        Put(data, 8, std::array{ 1.f, 0.f, 0.f });
        Put(data, 20, std::array{ 2.f, 0.f, 0.f });
        Put(data, 32, 0x307u);
        Put(data, 36, std::array{ 3.f, 0.f, 0.f });
        Put(data, 48, std::array{ .125f, .25f, .5f });
        Put(data, 60, std::array<std::uint8_t, 9>{ 0, 0, 0, 8, 4, 2, 16, 8, 4 });
        std::array<JointTrack::Key, 4> keys{};
        View remaining(data);
        REQUIRE(JointTrack::Read(remaining, keys, false));
        REQUIRE(remaining.empty());
        REQUIRE(keys[0][0] == 2.f && keys[1][0] == 3.f && keys[2][0] == 4.f && keys[3][0] == 5.f);
        REQUIRE(keys[2][1] == 1.f && keys[3][2] == 2.f);
        for (std::size_t cut = 0; cut < data.size(); ++cut)
        {
            remaining = View(data).first(cut);
            REQUIRE(!JointTrack::Read(remaining, keys, false));
            REQUIRE(remaining.size() == cut);
        }
        remaining = data;
        REQUIRE(!JointTrack::Read(remaining, keys, true));
        Put(data, 0, 0xFFFF01u);
        REQUIRE(!JointTrack::Read(remaining, keys, false));
        Put(data, 0, 0x401u);
        Put(data, 4, 0x201u);
        REQUIRE(!JointTrack::Read(remaining, keys, false));
        data.assign(4 + 12, std::byte{});
        Put(data, 0, 0x40Au);
        Put(data, 12, 0x3F800000u);
        remaining = data;
        REQUIRE(JointTrack::Read(remaining, keys, true) && remaining.empty());
        REQUIRE(keys[3][3] == 1.f);
    }

    constexpr unsigned Bank = 0x200; ///< Named actions.
    constexpr unsigned Rig = 0x600;  ///< Hierarchy and locators.

    /// @return A two-key clip with a rotating socket, a moving trigger hand and an independent support hand.
    Bytes Example()
    {
        using namespace black;
        Bytes data(0xA00);
        FirstPersonFile file{};
        file.Count = 7;
        file.Animations = Bank - 0x100;
        file.Skeleton = Rig - 0x100;
        Put(data, 0, file);
        Put(data, file.Animations, *ResourceKey::Encode("BNKS"));
        Put(data, file.Skeleton, *ResourceKey::Encode("RCBS"));
        for (auto section : { file.Animations, file.Skeleton })
        {
            Put(data, section + 8, 1u);
            Put(data, section + 12, 0x80u);
            Put(data, section + 0x88, 0x100u);
        }

        SkeletonFile skeleton{};
        skeleton.Size = 0x400;
        skeleton.Version = 21;
        skeleton.Hierarchy = 0x40;
        skeleton.Attachments = 0x48;
        Put(data, Rig, skeleton);
        Put(data, Rig + 0x40, SkeletonTable{ 42, 0x50 });
        Put(data, Rig + 0x48, SkeletonTable{ 2, 0x200 });
        Put(data, Rig + 0x50, SkeletonJoint{ -1, 0 });
        Put(data, Rig + 0x50 + 20 * 8, SkeletonJoint{ 9, 0 });
        SkeletonSocket socket{};
        socket.Key = 0xB060794F;
        socket.Parent = 7;
        Put(data, Rig + 0x200, socket);
        socket.Key = 0x15987491;
        socket.Parent = 20;
        socket.Rotation = { 0, 1, 0, 0 };
        Put(data, Rig + 0x230, socket);

        AnimationDictionary dictionary{};
        dictionary.Version = 8;
        dictionary.Size = 0x400;
        dictionary.Count = 2;
        dictionary.Entries = 0x40;
        Put(data, Bank, dictionary);
        Put(data, Bank + 0x40, 0x50u);
        Put(data, Bank + 0x44, 0x58u);
        Put(data, Bank + 0x50, AnimationEntry{ 0x60, 0x80 });
        Put(data, Bank + 0x58, AnimationEntry{ 0x70, 0x80 });
        Put(data, Bank + 0x60, "FP_TEST_S_100");
        Put(data, Bank + 0x70, "FP_TEST_S_101");
        AnimationNode node{};
        node.Type = 2;
        node.Count = 1;
        node.First = 0xA0;
        Put(data, Bank + 0x80, node);
        node.Type = 22;
        node.Count = 0;
        node.Range = 0xC0;
        node.First = 0x100;
        Put(data, Bank + 0xA0, node);
        Put(data, Bank + 0xC0, AnimationRange{ 0, 2, 2 });
        AnimationTrack track{};
        track.Keys = 2;
        track.Format = 4;
        Put(data, Bank + 0x100, track);
        std::size_t offset = Bank + 0x130;
        for (unsigned i = 0; i < 42; ++i)
        {
            Put(data, offset, 0x211u);
            offset += 4;
            if (i == 9)
            {
                Put(data, offset, 0x206u);
                Put(data, offset + 4, std::array{ 0.f, 0.f, 0.f, 1.f, 0.f, 0.f });
                offset += 28;
            }
            else
            {
                Put(data, offset, 0x209u);
                offset += 4;
            }
        }
        return data;
    }

    /// The simulated shot count, including a fast second shot and a host pause.
    void Playback()
    {
        auto clips = WeaponClips::Read(Example(), 0);
        REQUIRE(clips.Count);
        SoldierMotion motion;
        const auto pistol = *black::ResourceKey::Encode("BG1_GK1");
        REQUIRE(motion.Bind({ 2, 5 }, pistol, 1.f));
        float phase = 0;
        ClipPose frame;
        motion.Fire(1.f, .023f, 14);
        auto pose = motion.Sample(clips, 1.016f, false, true, 0, phase, frame);
        REQUIRE(pose.Action == multiplayer::Player::Firing && phase > 1.f);
        const float before = phase;
        pose = motion.Sample(clips, 1.016f, false, true, 0, phase, frame);
        REQUIRE(phase == before);
        motion.Fire(1.03f, .023f, 13);
        pose = motion.Sample(clips, 1.032f, false, true, 0, phase, frame);
        REQUIRE(pose.Action == multiplayer::Player::Firing && phase < before);
        pose = motion.Sample(clips, 1.25f, false, false, 0, phase, frame);
        REQUIRE(!pose.Action);
        // Only the first frame reports a reload. Simulate missing the
        // entire request on a second refill between consecutive draws.
        clips.Reload.Frames = 120;
        clips.Reload.Keys.resize(61);
        motion.Sample(clips, 2.f, true, false, 12, phase, frame);
        motion.Reload(clips, 2.02f);
        pose = motion.Sample(clips, 3.f, false, false, 12, phase, frame);
        REQUIRE(pose.Action == multiplayer::Player::Reloading && phase == 59.5f);
        motion.Fire(3.01f, .1f, 0);
        pose = motion.Sample(clips, 3.02f, false, true, 0, phase, frame);
        REQUIRE(pose.Action == multiplayer::Player::Firing);
        pose = motion.Sample(clips, 3.08f, false, false, 12, phase, frame);
        REQUIRE(pose.Action == multiplayer::Player::Reloading && phase == 0.f);
        REQUIRE(motion.Bind({ 2, 6 }, pistol, 3.1f));
        pose = motion.Sample(clips, 3.2f, false, false, 0, phase, frame);
        REQUIRE(!pose.Action && pose.Raised == 0.f);
        auto view = motion.Sight(3.2f, { 178, 178, 178, 0 }, { 0, .1f, -1 }, true);
        REQUIRE(std::abs(view.Forward[0]) < .001f && view.Forward[1] > .09f);
        view = motion.Sight(3.2f, { -175, -175, -175, 0 }, {}, false);
        REQUIRE(std::abs(view.Forward[0]) < .001f && view.Forward[1] > .09f);
        view = motion.Sight(3.27f, { -175, -175, -175, 0 }, { 0, 0, 1 }, true);
        REQUIRE(view.Forward[0] < -.08f && view.Forward[2] < -.99f);
        auto& burst = clips.Shots[0];
        burst.Frames = 122;
        burst.Keys.resize(61);
        const auto rifle = *black::ResourceKey::Encode("BG1_AK1");
        REQUIRE(motion.Bind({ 2, 6 }, rifle, 4.f));
        motion.Fire(4.f, .06f, 8);
        motion.Sample(clips, 4.045f, false, false, 0, phase, frame);
        REQUIRE(std::abs(phase - 4.5f) < .001f);
        motion.Fire(4.06f, .06f, 7);
        motion.Sample(clips, 4.09f, false, false, 0, phase, frame);
        REQUIRE(std::abs(phase - 9.f) < .001f);
        pose = motion.Sample(clips, 4.3f, false, false, 0, phase, frame);
        REQUIRE(!pose.Action && phase == 12.f);
    }

    /// Parse only bounded weapon sound triggers, then handle pauses, shell wraps and dropped packets.
    void EquipmentSounds()
    {
        using namespace black;
        Bytes bank(0xC0);
        AnimationTrigger insert{ 19.f, 64, 0, 96 };
        AnimationArgument argument{};
        argument.Format = 2;
        argument.Text = 128;
        Put(bank, 16, insert);
        Put(bank, 64, "animtrigger:gunaudio");
        Put(bank, 96, argument);
        Put(bank, 128, "Shell");
        WeaponSounds sounds;
        sounds.Read(bank, 502, 16, 1, 36.f, .65f);
        REQUIRE(sounds.Events.size() == 1 && sounds.Events[0].Time.Tick == 49);
        REQUIRE(sounds.Events[0].Key == *ResourceKey::Encode("Shell") && !sounds.Events[0].Shared);
        sounds.Read(bank, 502, 16, 500, 36.f, 1.f);
        sounds.Read(bank, 502, 16, 1, 17.f, 1.f);
        insert.Arguments = 0xFFFFFFFC;
        Put(bank, 16, insert);
        sounds.Read(bank, 502, 16, 1, 36.f, 1.f);
        REQUIRE(sounds.Events.size() == 1);
        REQUIRE(ActionTime::At("FP_SG_S_502", 11.f).Tick == 44);
        REQUIRE(!ActionTime::At("FP_SG_S_5xx", 1.f).Clip);
        REQUIRE(!ActionTime::At("FP_SG_S_502", -1.f).Clip);
        REQUIRE(!ActionTime::At("FP_SG_S_502", 600.f).Clip);
        CueTrack track;
        REQUIRE(track.Advance(sounds.Events, { 502, 44 }, 100).empty());
        REQUIRE(track.Advance(sounds.Events, { 502, 58 }, 128).size() == 1);
        REQUIRE(track.Advance(sounds.Events, { 502, 58 }, 144).empty());
        REQUIRE(track.Advance(sounds.Events, { 502, 8 }, 205).empty());
        REQUIRE(track.Advance(sounds.Events, { 502, 49 }, 330).size() == 1);
        REQUIRE(track.Advance(sounds.Events, {}, 388).empty());
        REQUIRE(track.Advance(sounds.Events, { 502, 120 }, 701).empty());
        REQUIRE(track.Advance(sounds.Events, { 502, 0xFFFF }, 710).empty());
        REQUIRE(track.Advance(sounds.Events, { 101, 53 }, 781).empty());
        unsigned played = 0;
        for (unsigned i = 0; i < 100; ++i)
        {
            track.Advance(sounds.Events, {}, 1000);
            played += static_cast<unsigned>(track.Advance(sounds.Events, { 502, 55 }, 1000).size());
        }
        REQUIRE(played == 4);

        // A burst on INSANE crosses two pin triggers per shot. Each actual
        // discharge covers its own animation without starving the next reload.
        constexpr WeaponCue cycle[] = { { { 100, 4 }, 1, false }, { { 100, 12 }, 2, false }, { { 101, 4 }, 3, false } };
        CueTrack burst;
        for (unsigned i = 0; i < 20; ++i)
        {
            const auto now = 1000 + 60 * i;
            burst.Discharge(now);
            REQUIRE(burst.Advance(cycle, { 100, 4 }, now).size() == 1);
            REQUIRE(burst.Advance(cycle, { 100, 12 }, now + 30).size() == 1);
        }
        REQUIRE(burst.Advance(cycle, { 101, 6 }, 2200).size() == 1);
        track.Discharge(1000);
        REQUIRE(track.Advance(cycle, { 101, 6 }, 1000).empty());
        REQUIRE(track.Advance(cycle, { 100, 13 }, 1000).size() == 2);
        track.Advance(cycle, {}, 1000);
        REQUIRE(track.Advance(cycle, { 100, 13 }, 1000).empty());
        track.Discharge(1000);
        track.Advance(cycle, {}, 1201);
        REQUIRE(track.Advance(cycle, { 100, 13 }, 1201).size() == 2);
        track.Advance(cycle, {}, 1201);
        REQUIRE(track.Advance(cycle, { 100, 13 }, 1201).size() == 1);
    }

    /// The view weapon's skew and depth must not move the world stock or support palm.
    void Contacts()
    {
        ClipPose rest;
        rest.Gun = Joint::View(47, -19);
        rest.Gun.Position = { -.185f, -.169f, .196f };
        const auto aligned = rest.Gun.Straighten().Transform(rest.Gun);
        for (unsigned i = 0; i < 3; ++i)
        {
            REQUIRE(std::abs(aligned.Position[i] - rest.Gun.Position[i]) < .0001f);
            REQUIRE(std::abs(aligned.Forward[i] - Joint{}.Forward[i]) < .0001f);
        }
        ArmPose pose{ aligned, rest.Gun.Straighten().Transform(rest.Support), true };
        pose.Raised = 1.f;
        for (auto key : { "BG1_GK1", "BG1_M16", "BG1_AK1", "BG1_MP1", "BG1_P90", "BG1_SNR", "BG1_RM1", "BG1_SHG" })
        {
            const auto hold = WeaponHold::For(*black::ResourceKey::Encode(key));
            auto trigger = hold.Place(pose, rest);
            const auto palm = hold.Grip(trigger, pose, rest);
            for (unsigned i = 0; i < 3; ++i)
            {
                REQUIRE(std::abs(trigger.Position[i] - hold.Sight[i] - WeaponHold::Trigger[i]) < .0001f);
                REQUIRE(std::abs(palm[i] - hold.Sight[i] - hold.Wrist[i]) < .0001f);
            }
        }
        const auto pump = WeaponHold::For(*black::ResourceKey::Encode("BG1_RM1"));
        pose.Gun = {};
        pose.Support.Position = { .034f, -.026f, -.09f };
        const auto contact = pump.Grip({}, pose, {});
        for (unsigned i = 0; i < 3; ++i)
            REQUIRE(std::abs(contact[i] - pump.Wrist[i] + WeaponHold::Trigger[i] - pose.Support.Position[i]) < .0001f);
        const auto launcher = WeaponHold::For(*black::ResourceKey::Encode("BG1_RPG"));
        REQUIRE(!launcher.Stowed);
        REQUIRE(launcher.Wrist[2] > .12f && launcher.Wrist[2] < .17f);
        REQUIRE(WeaponHold::For(*black::ResourceKey::Encode("BG1_GK1")).Stowed);
        REQUIRE(!WeaponHold::For(*black::ResourceKey::Encode("BG1_PST")).Stowed);
    }

    /// Malformed input must not leak a partial rig into the renderer.
    void Bundles()
    {
        auto data = Example();
        const auto clips = WeaponClips::Read(data, 0);
        REQUIRE(clips.Count == 1 && clips.Reload.Frames == 3.f);
        const auto frame = clips.Reload.At(1.f);
        REQUIRE(std::abs(frame.Gun.Position[0] - .5f) < .001f && frame.Support.Position[0] == 0.f);
        REQUIRE(frame.Gun.Forward[2] < -.999f);
        REQUIRE(clips.Shots.front().At(80.f).Gun.Position[0] == 1.f);
        REQUIRE(WeaponClips::Read(data, 42).Count == 0);
        REQUIRE(WeaponClips::Read(View(data).first(Rig + 0x10), 0).Count == 0);
        Put(data, Rig + 0x50 + 7 * 8, 7u);
        REQUIRE(WeaponClips::Read(data, 0).Count == 0);
        data = Example();
        Put(data, Bank + 0x100 + 0x14, 0xFFFFFFFFu);
        REQUIRE(WeaponClips::Read(data, 0).Count == 0);
        data = Example();
        Put(data, Bank + 0x40, 0xFFFFFFFFu);
        REQUIRE(WeaponClips::Read(data, 0).Count == 0);
    }
}

static int Run()
{
    Channels();
    Bundles();
    Playback();
    Contacts();
    EquipmentSounds();
    return 0;
}

static const runner::tests::Suite Test(BRUNNER_TEST_NAME, Run);
