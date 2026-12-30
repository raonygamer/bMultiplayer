#include <multiplayer/campaign/Actors.hpp>

#include <multiplayer/campaign/Grip.hpp>
#include <multiplayer/campaign/Life.hpp>
#include <multiplayer/campaign/WeaponHold.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/black/Display.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/game/Posture.hpp>

#include <algorithm>
#include <cmath>
#include <string_view>
#include <utility>

namespace multiplayer::campaign
{
    using black::Character;
    using black::MuzzleTransform;
    using black::WeaponBones;
    using foundry::GPointer;

    namespace
    {
        /// @param body Partner currently in the scene.
        /// @return Whether the camera is inside this body.
        bool Inside(const Character& body) noexcept
        {
            const auto* display = black::Display::Get();
            const auto* frame = display ? display->Camera.GetFrame() : nullptr;
            if (!frame)
                return false;
            const auto& eye = frame->World.Position.Direction;
            const float x = eye[0] - body.Position[0];
            const float y = eye[1] - body.Position[1];
            const float z = eye[2] - body.Position[2];
            const float height = body.Crouch ? 1.55f : 2.f;
            return y > -.15f && y < height && x * x + z * z < .42f * .42f;
        }

        /// @param view Follow camera while the usual visibility test still uses the downed player.
        /// @param body Soldier whose firing arm alone would survive the offscreen mask.
        /// @return Whether the camera could see the body, allowing for its extent at close range.
        bool InFront(const ViewFrame& view, const Character& body) noexcept
        {
            float depth = 0.f;
            for (std::size_t axis = 0; axis < 3; ++axis)
                depth += (body.Position[axis] - view[3][axis]) * view[2][axis];
            return depth > -2.f;
        }

        /// @param body Partner with an available full arm palette.
        /// @return Whether the active camera, including a spectator, is close enough to see the detailed grip.
        bool Close(const Character& body) noexcept
        {
            const auto* display = black::Display::Get();
            const auto* camera = display ? display->Camera.GetFrame() : nullptr;
            if (!camera)
                return false;
            const auto& eye = camera->World.Position.Direction;
            const auto x = body.Position[0] - eye[0];
            const auto y = body.Position[1] + 1.f - eye[1];
            const auto z = body.Position[2] - eye[2];
            return x * x + y * y + z * z <= 12.f * 12.f;
        }

        /// @param value Homogeneous point or axis in model space.
        /// @return Spatial components.
        Vector XYZ(const black::Vector4& value) noexcept
        {
            return { value[0], value[1], value[2] };
        }

        /// @param frame Bone to reorient without changing its homogeneous lanes.
        /// @param swing Shortest rotation into the new pose.
        void Turn(MuzzleTransform& frame, const foundry::game::Swing& swing) noexcept
        {
            for (auto* axis : { &frame.Right, &frame.Up, &frame.Forward })
                std::ranges::copy(swing.Apply(XYZ(*axis)), axis->begin());
        }

        /// @param from Source point.
        /// @param to Other point.
        /// @param weight Fraction of the displacement.
        /// @return Interpolated point.
        Vector Between(Vector from, Vector to, float weight) noexcept
        {
            for (std::size_t i = 0; i < 3; ++i)
                from[i] = std::lerp(from[i], to[i], weight);
            return from;
        }

        /// @param out Live attachment or queued skin joint.
        /// @param frame New pose retaining the original homogeneous lanes.
        void WriteJoint(MuzzleTransform& out, const Joint& frame) noexcept
        {
            std::ranges::copy(frame.Right, out.Right.begin());
            std::ranges::copy(frame.Up, out.Up.begin());
            std::ranges::copy(frame.Forward, out.Forward.begin());
            std::ranges::copy(frame.Position, out.Position.begin());
        }

        /// @param pose Copy of the native skeleton, indexed by palette entry.
        /// @param map Rig's bone-to-palette mapping.
        /// @param base Shoulder joint followed by elbow and wrist.
        /// @param goal Desired palm transform, corrected in place for reach.
        /// @param pole Outward direction of elbow bend.
        /// @return Whether the lengths of the upper arm and forearm were preserved.
        bool Bend(std::span<MuzzleTransform> pose, const std::int32_t* map, unsigned base, Joint& goal, Vector pole) noexcept
        {
            auto& upper = pose[map[base]];
            auto& lower = pose[map[base + 1]];
            auto& palm = pose[map[base + 2]];
            foundry::game::Limb arm;
            if (!arm.Reach(XYZ(upper.Position), XYZ(lower.Position), XYZ(palm.Position), goal.Position, pole))
                return false;
            Turn(upper, arm.Upper);
            Turn(lower, arm.Lower);
            std::ranges::copy(arm.Hinge, lower.Position.begin());
            goal.Position = arm.End;
            WriteJoint(palm, goal);
            return true;
        }

        /// @param pose Private copy of the current skin.
        /// @param map Native joint to skin transform indices.
        /// @param legs Previous samples for this partner.
        /// @param time Level time in seconds.
        /// @param speed Horizontal gait speed.
        void Step(std::span<MuzzleTransform> pose, const std::int32_t* map, std::array<LegTrack, 2>& legs, float time, float speed) noexcept
        {
            // In SH and TM skins the two chains follow the head in the
            // logical hierarchy. Their physical palette order can differ.
            constexpr unsigned FirstLeg = WeaponBones::Head + 1;
            static_assert(FirstLeg + 2 * 4 == WeaponBones::SoldierJoints);
            for (unsigned i = FirstLeg; i < WeaponBones::SoldierJoints; ++i)
                if (static_cast<std::size_t>(map[i]) >= pose.size())
                    return;
            const auto read = [&](unsigned i)
            {
                const auto& bone = pose[map[i]];
                return Joint{ XYZ(bone.Right), XYZ(bone.Up), XYZ(bone.Forward), XYZ(bone.Position) };
            };
            unsigned i = FirstLeg;
            for (auto& track : legs)
            {
                LegTrack::Pose leg{ read(i), read(i + 1), read(i + 2), read(i + 3) };
                if (track.Follow(leg, time, speed))
                {
                    WriteJoint(pose[map[i]], leg.Hip);
                    WriteJoint(pose[map[i + 1]], leg.Knee);
                    WriteJoint(pose[map[i + 2]], leg.Ankle);
                    WriteJoint(pose[map[i + 3]], leg.Toe);
                }
                i += 4;
            }
        }

        /// @param body Character providing the model-to-world axes.
        /// @param right View's lateral axis in world space.
        /// @param up View's vertical axis in world space.
        /// @param forward View direction in world space.
        /// @return Camera orientation relative to the soldier, without the first-person eye translation.
        Joint RelativeView(const Character& body, Vector right, Vector up, Vector forward) noexcept
        {
            const Joint parent{ body.Basis[0].Direction, body.Basis[1].Direction, body.Basis[2].Direction };
            return { parent.Inverse(right), parent.Inverse(up), parent.Inverse(forward) };
        }

        /// @param pose Copy of the current skin.
        /// @param map Logical joint map for this body.
        /// @param view Look axes relative to the body.
        /// @param arms First-person hand placement, including sight alignment.
        void Look(std::span<MuzzleTransform> pose, const std::int32_t* map, const Joint& view, const ArmPose& arms) noexcept
        {
            if (static_cast<std::size_t>(map[WeaponBones::Head]) >= pose.size())
                return;
            auto& head = pose[map[WeaponBones::Head]];
            // The soldier faces down the negative Y axis of the head joint.
            // Preserve a small amount of native neck motion, without the NPC
            // idle glance which can turn the face away from the sights.
            const Joint native{ XYZ(head.Right), XYZ(head.Up), XYZ(head.Forward), XYZ(head.Position) };
            const Joint neutral{ { -1, 0, 0 }, { 0, .075f, -.99718f }, { 0, -.99718f, -.075f } };
            // Aiming with a shoulder stock brings the cheek to its edge.
            // Tilt the head over the comb without driving the stock into the face.
            constexpr Joint cheek{ { -.9781f, -.2079f, 0 }, { -.0156f, .0734f, -.99718f }, { .2073f, -.9754f, -.075f } };
            const float lean = arms.Raised * (1.f - arms.Released) * std::clamp((-.04f - arms.Gun.Position[0]) * 12.f, 0.f, 1.f);
            auto gaze = view.Transform(Joint::Blend(neutral, cheek, lean));
            gaze.Position = native.Position;
            const float watch = std::clamp((arms.Gun.Forward[1] - .32f) * 1.6f, 0.f, 1.f);
            WriteJoint(head, Joint::Blend(gaze, native, std::lerp(.18f - arms.Raised * .13f, .32f, watch)));
        }

        /// @param pose Soldier skin, in model space.
        /// @param map Native skin lookup.
        /// @param amount Turn from a bladed rifle hold into a two-handed pistol hold.
        void SquareShoulders(std::span<MuzzleTransform> pose, const std::int32_t* map, float amount) noexcept
        {
            // The rifle pose puts the support shoulder 20 cm further forward.
            // Pivot the upper chest around the spine so both forearms can
            // extend to the same point without moving the feet or the hips.
            constexpr unsigned Chest = 6;
            const auto centre = XYZ(pose[map[Chest]].Position);
            const auto angle = .59f * amount;
            const auto s = std::sin(angle), c = std::cos(angle);
            const Joint turn{ { c, 0, -s }, { 0, 1, 0 }, { s, 0, c }, centre };
            for (unsigned i = Chest; i <= WeaponBones::Head; ++i)
            {
                auto& bone = pose[map[i]];
                Joint local{ XYZ(bone.Right), XYZ(bone.Up), XYZ(bone.Forward), XYZ(bone.Position) };
                for (unsigned k = 0; k < 3; ++k)
                    local.Position[k] -= centre[k];
                WriteJoint(bone, turn.Transform(local));
            }
        }

        /// @param reach Continuity of the arm when it leaves the first-person view.
        /// @param now Current animation time in milliseconds.
        /// @param key Equipped world weapon.
        /// @param pistol Use the shorter two-handed grip.
        /// @param rig Living soldier with a held weapon.
        /// @param pose Destination palette used only by the renderer.
        /// @param detailed Whether the receiver shares the view model's exact grip spacing.
        /// @param arms First-person wrists in eye space and magazine corrected by the grip solver.
        /// @param rest Native bind pose, before any first-person camera correction.
        /// @param view Camera orientation and horizontal eye displacement relative to the animated root.
        /// @return True when the gun and both arms share one solved pose.
        bool Retarget(SupportPath& reach, std::uint64_t now, std::uint64_t key, bool pistol, black::WeaponRig& rig, std::span<MuzzleTransform> pose, bool detailed, ArmPose& arms, const ClipPose& rest, Joint view) noexcept
        {
            const auto* map = rig.Bones->Joints.Get();
            if (!map || !rig.Weapon || rig.Bones->Weapon < 0)
                return false;
            for (unsigned i = 6; i <= WeaponBones::Head; ++i)
                if (static_cast<std::size_t>(map[i]) >= pose.size())
                    return false;
            std::copy_n(rig.Palette->Current.Get(), pose.size(), pose.begin());
            foundry::game::Posture::Follow(pose, { map, WeaponBones::SoldierJoints }, view.Position);
            if (pistol)
                SquareShoulders(pose, map, 1.f - .55f * arms.Released);
            const auto left = XYZ(pose[map[WeaponBones::LeftShoulder]].Position);
            const auto right = XYZ(pose[map[WeaponBones::RightShoulder]].Position);
            view.Position = Between(left, right, .5f);

            const auto hold = WeaponHold::For(key);
            auto gun = view.Transform(hold.Place(arms, rest));

            // Rest orientations measured in the common 25-joint soldier skin.
            // The sockets have different axes from the two first-person palms.
            constexpr Joint TriggerPalm{ { -.573f, -.708f, .413f }, { .004f, .502f, .865f }, { -.819f, .497f, -.285f } };
            constexpr Joint SupportPalm{ { -.422f, -.897f, -.128f }, { .905f, -.426f, -.002f }, { -.053f, -.117f, .992f } };
            auto firing = view.Transform(arms.Trigger).Transform(TriggerPalm);
            firing.Position = gun.Position;
            if (!Bend(pose, map, WeaponBones::RightShoulder, firing, view.Rotate({ -.63f, -1.f, -.17f })))
                return false;
            gun.Position = firing.Position;
            Joint free = arms.Support;
            for (unsigned i = 0; i < 3; ++i)
                free.Position[i] -= arms.Gun.Position[i];
            auto support = view;
            support.Position = firing.Position;
            auto hand = support.Transform(free).Transform(SupportPalm);
            const bool stowed = hold.Stowed;
            const Vector belt{ left[0] + .065f, left[1] - .37f, left[2] + .027f };
            const auto grip = stowed ? belt : detailed ? hand.Position
                                                       : hold.Grip(gun, arms, rest);
            const auto requested = hand.Position;
            if (arms.Released > 0 && (arms.Action == Player::Reloading || !arms.Action))
            {
                // Outside the first-person frustum a hand can move straight
                // forward to fake a pouch. Retarget that stroke to the belt.
                const auto span = arms.Gun.Inverse(free.Position);
                const auto depth = stowed ? std::max(span[0] - .06f, -span[1] - .08f) : -span[1] - .16f;
                const float fraction = std::clamp(depth / (stowed ? .19f : .27f), 0.f, 1.f);
                hand.Position = Between(hand.Position, belt, (stowed ? 1.f : arms.Released) * fraction * fraction * (3.f - 2.f * fraction));
            }
            // Both wrists use the actual sampled rotations, including during
            // recoil. Only the mesh contact fades out for a released hand.
            hand.Position = Between(grip, hand.Position, arms.Released);
            hand.Position = reach.Follow(hand.Position, arms.Action == Player::Reloading || arms.Released > 0.f, now);
            if (!Bend(pose, map, WeaponBones::LeftShoulder, hand, view.Rotate({ .44f, -1.f, -.2f })))
                return false;
            if (arms.Action == Player::Reloading)
            {
                Vector change{};
                for (unsigned i = 0; i < 3; ++i)
                    change[i] = hand.Position[i] - requested[i];
                const auto delta = gun.Inverse(change);
                const auto& shift = arms.Magazine.Position;
                const auto moving = std::clamp((std::abs(shift[0]) + std::abs(shift[1]) + std::abs(shift[2]) - .025f) / .10f, 0.f, 1.f);
                for (unsigned i = 0; i < 3; ++i)
                    arms.Magazine.Position[i] += delta[i] * moving;
            }
            const auto wrist = gun.Rotate(WeaponHold::Trigger);
            for (unsigned i = 0; i < 3; ++i)
                gun.Position[i] -= wrist[i];
            Look(pose, map, view, arms);
            WriteJoint(rig.Weapon->Local, gun);
            return true;
        }

        /// @param rig Live animation and weapon socket.
        /// @param output Stable guest storage for the queued draw.
        /// @return Whether the animated rifle grip could be replaced safely.
        bool PoseArm(const black::WeaponRig& rig, std::span<MuzzleTransform> output) noexcept
        {
            const auto map = rig.Bones->Joints;
            if (!map || !rig.Weapon || rig.Bones->Weapon < 0)
                return false;
            const std::array<std::size_t, 4> chain = {
                static_cast<std::size_t>(map[WeaponBones::LeftShoulder]), static_cast<std::size_t>(map[WeaponBones::LeftElbow]),
                static_cast<std::size_t>(map[WeaponBones::LeftWrist]), static_cast<std::size_t>(map[WeaponBones::RightWrist])
            };
            if (std::ranges::any_of(chain, [output](auto index)
            {
                return index >= output.size();
            }))
                return false;
            const auto [arm, forearm, hand, firing] = chain;
            const auto* source = rig.Palette->Current.Get();
            const auto& weapon = rig.Weapon->Local;
            Grip pose;
            if (!pose.Solve(XYZ(source[arm].Position), XYZ(source[forearm].Position), XYZ(source[hand].Position), XYZ(source[firing].Position), XYZ(weapon.Right), XYZ(weapon.Up), XYZ(weapon.Forward)))
                return false;
            std::copy_n(source, output.size(), output.begin());
            Turn(output[arm], pose.Upper);
            Turn(output[forearm], pose.Lower);
            Turn(output[hand], pose.Hand);
            std::ranges::copy(pose.Elbow, output[forearm].Position.begin());
            std::ranges::copy(pose.Wrist, output[hand].Position.begin());
            return true;
        }

        /// The draw list keeps its own pointer. Restore the animator for physics, attachments and the next tick.
        struct RestorePalette
        {
            GPointer<MuzzleTransform>& Current; ///< Original rig's current palette.
            GPointer<MuzzleTransform> Saved;    ///< Unmodified animation matrices.

            /// Restore even when the title exits through a guest exception.
            ~RestorePalette()
            {
                Current = Saved;
            }
        };
    }

    void Actors::SendArms(const Player& local, const Character& body, const Room& room) const
    {
        const auto rig = body.Rig;
        const auto held = body.Carried.Weapon;
        if (!rig || !rig->Palette || !rig->Palette->Current || !rig->Muzzle || !held || !held->Definition || held->ID + 1 != local.Weapon)
            return;
        const auto& palette = *rig->Palette;
        if (!rig->Bones)
            return;
        const auto wrists = rig->Bones->FirstPersonWrists(palette.Count);
        if (!wrists)
            return;
        const auto& socket = rig->Muzzle->Local;
        const auto& palm = palette.Current[wrists->Support];
        const auto& trigger = palette.Current[wrists->Trigger];
        const auto& frame = body.WeaponView;
        Joint root{ frame.Right.Direction, frame.Up.Direction, frame.Forward.Direction, frame.Position.Direction };
        if (const auto* clips = library.Find(held->ID, held->Definition->Name))
        {
            const Joint& rest = clips->Shots.front().Keys.front().Gun;
            // View models point inward at rest. When an optic has already
            // brought the model onto the eye axis, retain that alignment.
            const float centring = std::clamp(std::abs(root.Position[0]) / std::max(std::abs(rest.Position[0]), .05f), 0.f, 1.f);
            root = root.Transform(Joint::Blend(rest.Straighten(), {}, centring));
            for (unsigned i = 0; i < 3; ++i)
                root.Position[i] -= frame.Position.Direction[i] * centring;
        }
        // The sight and recoil transform follows the animated wrists. A slide
        // moves independently of the trigger hand, so only take its axes.
        const auto gun = root.Transform({ XYZ(socket.Right), XYZ(socket.Up), XYZ(socket.Forward), XYZ(trigger.Position) });
        const auto left = root.Transform({ XYZ(palm.Right), XYZ(palm.Up), XYZ(palm.Forward), XYZ(palm.Position) });
        ArmSample sample;
        ArmPose pose{ gun, left, held->Aiming != 0 };
        pose.Trigger = root.Transform({ XYZ(trigger.Right), XYZ(trigger.Up), XYZ(trigger.Forward) });
        pose.View = { body.View.Right.Direction, body.View.Up.Direction, body.View.Forward.Direction };
        const auto& name = rig.As<black::AnimationController>()->Name;
        const auto size = static_cast<std::size_t>(std::ranges::find(name, '\0') - std::begin(name));
        // BLACK lets the shell counter run across repeated clips.
        const auto phase = palette.Frames > 0.f && palette.Sampled >= palette.Frames ? std::fmod(palette.Sampled, palette.Frames) : palette.Sampled;
        pose.Clock = ActionTime::At({ name, size }, phase);
        const auto action = local.Stance & Player::Action;
        pose.Released = (action && action != Player::Firing) ? 1.f : 0.f;
        if (action == Player::Reloading)
        {
            const auto key = held->Definition->Name;
            pose.Magazine = WeaponParts::Sample(key, *rig, XYZ(trigger.Position), palm);
            // After insertion both clips park the free hand off screen.
            if ((key == *black::ResourceKey::Encode("BG1_GK1") && palette.Sampled >= 74.f) ||
                (key == *black::ResourceKey::Encode("BG1_SMG") && palette.Sampled >= 162.f))
                pose.Released = 0;
        }
        if (!sample.Encode(local, pose, lastUpdate))
            return;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            if (room.Mode == Role::Guest ? slot == 0 : slot != room.Local && (room.Members & (1u << slot)))
                network.Send(slot, Stream::Arms, { reinterpret_cast<const std::uint8_t*>(&sample), sizeof(sample) });
    }

    bool Actors::IsSidearm(std::uint64_t weapon) noexcept
    {
        return weapon == *black::ResourceKey::Encode("BG1_PST") || weapon == *black::ResourceKey::Encode("BG1_GK1") || weapon == *black::ResourceKey::Encode("BG1_MGN");
    }

    void Actors::PrepareGrip(std::size_t slot)
    {
        if (slot >= palettes.size() || palettes[slot])
            return;
        const auto block = foundry::GAllocator::Allocate(sizeof(Palette) * 2 + 15);
        if (block)
        {
            palettes[slot] = GPointer<Palette>((block.GetAddress() + 15) & ~15u);
            for (auto& frame : std::span(palettes[slot].Get(), 2))
                frame.Unused = {};
        }
    }

    void Actors::PrepareSoldier(const Character& body, std::size_t index)
    {
        const auto held = body.Carried.Weapon;
        if (index >= soldiers.size() || !held || !held->Definition || held->ID >= parts.size() - 1)
            return;
        const auto key = held->Definition->Name;
        if (!IsSidearm(key) && !library.Find(held->ID, key))
            return;
        PrepareGrip(Capacity + index);
        if (body.Attachments)
            parts[held->ID + 1].Prepare(key, body.Attachments->Weapon);
    }

    void Actors::Discharge(const Character& body, float time, float interval)
    {
        const auto held = body.Carried.Weapon;
        if (!active || !body.Brain || body.Brain->Index >= soldiers.size() || IsPartner(body.Object.Key) ||
            !held || !held->Definition || !held->Primary || !(interval > 0.f))
            return;
        auto& motion = soldiers[body.Brain->Index];
        motion.Bind(body.Object.Key, held->Definition->Name, time);
        motion.Fire(time, interval, held->Primary->Rounds);
    }

    bool Actors::Helmet(std::uint8_t slot, Vector& position) const noexcept
    {
        const auto* body = Partner(slot);
        const auto rig = body ? body->Rig : nullptr;
        if (!rig || !rig->Bones || !rig->Bones->Joints || !rig->Palette ||
            rig->Palette->Count != Joints || !rig->Palette->Current)
            return false;
        const auto head = static_cast<unsigned>(rig->Bones->Joints[WeaponBones::Head]);
        if (head >= Joints)
            return false;
        // The two-handed pistol pose also pivots the neck about the spine.
        // Read the same buffer as Character::Submit when the pose is ready.
        const auto buffer = rig->Palette->GetBuffer();
        const bool posed = buffer && palettes[slot] && prepared[slot] == rig->Palette->Current;
        const auto& bone = posed ? palettes[slot][*buffer].Transforms[head] : rig->Palette->Current[head];
        const auto point = XYZ(bone.Position);
        const Joint root{ body->Basis[0].Direction, body->Basis[1].Direction, body->Basis[2].Direction };
        auto offset = root.Rotate(point);
        if (!(offset[1] > .3f && offset[1] < 2.f))
            return false;
        for (unsigned axis = 0; axis < 3; ++axis)
            position[axis] = body->Position[axis] + offset[axis];
        position[1] += .21f;
        return true;
    }

    bool Actors::ApplyArms(black::WeaponRig& rig, std::size_t slot)
    {
        const auto body = rig.Owner;
        if (slot >= palettes.size() || !body || !rig.Bones || !rig.Palette || rig.Palette->Count != Joints || !palettes[slot] ||
            !body->Carried.Weapon || !body->Carried.Weapon->Definition || body->LifeState != Character::Alive)
            return false;
        const auto buffer = rig.Palette->GetBuffer();
        if (!buffer)
            return false;
        const auto held = body->Carried.Weapon;
        const auto key = held->Definition->Name;
        const auto* clips = library.Find(held->ID, key);
        if (!clips)
            return false;
        const auto& rest = clips->Shots.front().Keys.front();
        Joint camera;
        ArmPose arms;
        SupportPath* path = nullptr;
        if (slot < Capacity)
        {
            auto& partner = partners[slot];
            const auto* player = network.GetPlayer(static_cast<std::uint8_t>(slot));
            if (partner.Body != body || !partner.Model || !player || player->Weapon != partner.Weapon)
                return false;
            camera = partner.Movement.GetFrame().View;
            if (partner.Arms.Present(lastUpdate, camera, arms))
                camera = arms.View;
            else
            {
                // Keep a stable grip while the next pose is in flight. Never
                // let the AI animation take over during a lost burst of packets.
                const auto zero = rest.Gun.Straighten();
                arms.Gun = zero.Transform(rest.Gun);
                arms.Support = zero.Transform(rest.Support);
                arms.Trigger = zero.Transform(rest.Trigger);
                arms.Aiming = held->Aiming != 0;
                arms.Raised = arms.Aiming ? 1.f : 0.f;
            }
            path = &partner.Reach;
        }
        else
        {
            const auto brain = body->Brain;
            const auto* world = black::World::Get();
            if (!world || !brain || !brain->IsRunning() || brain->Body != body || brain->Remove || !body->Attachments ||
                !body->Attachments->Weapon || body->Hit || brain->Melee || brain->Throw || held->State >= 0x1B ||
                body->FireRequest == black::AnimationRequest::Throw || body->FireRequest == black::AnimationRequest::Strike ||
                body->FireRequest == black::AnimationRequest::Hit)
                return false;
            const float time = world->Timer.Time;
            auto& motion = soldiers[slot - Capacity];
            motion.Bind(body->Object.Key, key, time);
            const bool reload = held->State == 4 || body->FireRequest == black::AnimationRequest::Reload;
            const bool aim = held->Aiming || brain->Fire || held->State == 1;
            ClipPose frame;
            float phase;
            arms = motion.Sample(*clips, time, reload, aim, held->Primary ? held->Primary->Rounds : 0, phase, frame);
            if (arms.Action == Player::Reloading)
                arms.Magazine = WeaponParts::Sample(key, frame, phase);
            const auto& angles = brain->Angles;
            if (!(std::abs(angles[1]) <= 720.f && std::abs(angles[2]) <= 720.f && std::abs(angles[3]) <= 100.f))
                return false;
            auto sightLine = XYZ(held->Aim);
            if (sightLine != Vector{})
            {
                for (unsigned i = 0; i < 3; ++i)
                    sightLine[i] -= body->Position[i];
                sightLine[1] -= body->Crouch ? 1.05f : 1.5f;
            }
            camera = motion.Sight(time, angles, sightLine, arms.Aiming);
            path = &motion.Reach;
        }
        auto view = RelativeView(*body, camera.Right, camera.Up, camera.Forward);
        if (slot < Capacity)
        {
            // Use the sampled eye and feet together. Wrist samples carry only rotation,
            // and the native actor can be one physics step ahead of the rendered pose.
            const auto& player = partners[slot].Movement.GetFrame();
            const auto& eye = player.View.Position;
            const Joint root{ body->Basis[0].Direction, body->Basis[1].Direction, body->Basis[2].Direction };
            view.Position = root.Inverse({ eye[0] - player.Feet[0], 0.f, eye[2] - player.Feet[2] });
        }
        auto& palette = palettes[slot][*buffer];
        auto& pose = palette.Transforms;
        palette.Model = {};
        if (slot < Capacity && body->Attachments && !body->Attachments->Selected && Close(*body))
            palette.Model = models[held->ID].Prepare(library, held->ID, body->Attachments->Weapon);
        if (!Retarget(*path, lastUpdate, key, IsSidearm(key), rig, pose, !!palette.Model.Complete, arms, rest, view))
            return false;
        if (slot < Capacity)
        {
            const auto* world = black::World::Get();
            if (world)
                Step(pose, rig.Bones->Joints.Get(), partners[slot].Legs, world->Timer.Time, partners[slot].Movement.GetFrame().Speed);
        }
        magazines[slot] = arms.Magazine;
        prepared[slot] = rig.Palette->Current;
        return true;
    }

    void Actors::AttachModels(Character& body, Palette& palette) noexcept
    {
        const Joint root{ body.Basis[0].Direction, body.Basis[1].Direction, body.Basis[2].Direction, XYZ(body.Position) };
        for (std::size_t i = 0; i < body.Accessories.size(); ++i)
        {
            auto& mount = body.Accessories[i];
            if (!mount || !mount->Frame)
                continue;
            const auto socket = body.Rig->GetSocket(mount->Frame);
            if (!socket || socket->Parent >= palette.Transforms.size())
                continue;
            Joint offset;
            if (!offset.Orient(socket->Rotation))
                continue;
            offset.Position = socket->Position;
            const auto& bone = palette.Transforms[socket->Parent];
            const Joint parent{ XYZ(bone.Right), XYZ(bone.Up), XYZ(bone.Forward), XYZ(bone.Position) };
            const auto local = parent.Transform(offset);
            auto& item = palette.Equipment[i];
            item.Frame = *mount->Frame;
            WriteJoint(item.Frame.Local, local);
            WriteJoint(item.Frame.World, root.Transform(local));
            item.Model = *mount;
            item.Model.Frame = GPointer<black::WeaponFrame>::Of(&item.Frame);
            mount = GPointer<black::CharacterAttachments>::Of(&item.Model);
        }
    }

    void Actors::InstallView(foundry::HookGroup& hooks, const Life& life)
    {
        if (!Character::Submit)
            return;
        if (black::WeaponRig::SelectDetail)
            hooks.HookFunction(black::WeaponRig::SelectDetail, [this, &life](auto& original, GPointer<black::WeaponRig> rig)
            {
                if (!active || !rig || rig->FullDetail || !rig->Owner || rig->Owner->Rig != rig)
                    return original(rig);
                const auto& body = *rig->Owner;
                const auto* view = life.GetSpectator().GetView();
                if (!IsPartner(body.Object.Key) && !(view && body.Brain && InFront(*view, body)))
                    return original(rig);
                // Both hands are needed for a partner's pose even when the local
                // character looks away. Only override the native joint selection,
                // never the actor's own perception, distance or playback controls.
                struct RestoreDetail
                {
                    std::uint8_t& Value;
                    ~RestoreDetail()
                    {
                        Value = 0;
                    }
                } restore{ rig->FullDetail };
                rig->FullDetail = 1;
                original(rig);
            });
        if (black::WeaponRig::UpdateAttachments)
            hooks.HookFunction(black::WeaponRig::UpdateAttachments, [this](auto& original, GPointer<black::WeaponRig> rig)
            {
                if (!active || !rig || !rig->Owner || !rig->Weapon || rig->Owner->Rig != rig)
                    return original(rig);
                std::size_t slot = PartnerSlot(rig->Owner->Object.Key);
                if (slot >= Capacity)
                {
                    const auto brain = rig->Owner->Brain;
                    if (!brain || brain->Index >= soldiers.size() || rig->Owner->Type == Character::Player)
                        return original(rig);
                    slot = Capacity + brain->Index;
                }
                prepared[slot] = nullptr;
                const auto saved = rig->Weapon->Local;
                if (!ApplyArms(*rig, slot))
                    return original(rig);
                // BLACK composes Local with the actor root into World. Leave the
                // animator's local value untouched for the following update.
                struct RestoreAttachment
                {
                    MuzzleTransform& Local;
                    MuzzleTransform Saved;
                    ~RestoreAttachment()
                    {
                        Local = Saved;
                    }
                } restore{ rig->Weapon->Local, saved };
                original(rig);
            });
        hooks.HookFunction(Character::Submit, [this, &life](auto& original, GPointer<Character> body, std::uint32_t flags)
        {
            if (!body)
                return original(body, flags);
            std::size_t slot = PartnerSlot(body->Object.Key);
            if (slot < Capacity)
            {
                if ((life.Watching() == slot && !life.GetSpectator().Camera().ShowsBody()) || Inside(*body))
                    return;
                const auto& partner = partners[slot];
                if (partner.Body != body || !partner.Model)
                    return original(body, flags);
            }
            else
            {
                if (!active || body->Type == Character::Player || !body->Brain || body->Brain->Index >= protocol::NPCCount)
                    return original(body, flags);
                slot = Capacity + body->Brain->Index;
                const auto held = body->Carried.Weapon;
                if (!palettes[slot] || !body->Brain->IsRunning() || body->Brain->Body != body || !held || !held->Definition || held->ID >= parts.size() - 1)
                    return original(body, flags);
            }
            if (!palettes[slot] || body->LifeState != Character::Alive)
                return original(body, flags);
            const auto rig = body->Rig;
            if (!rig || !rig->Bones || !rig->Palette || rig->Palette->Count != Joints)
                return original(body, flags);
            auto& animation = *rig->Palette;
            const auto buffer = animation.GetBuffer();
            if (!buffer)
                return original(body, flags);
            auto& pose = palettes[slot][*buffer].Transforms;
            const bool sidearm = slot < Capacity ? partners[slot].Sidearm : IsSidearm(body->Carried.Weapon->Definition->Name);
            if (prepared[slot] != animation.Current && (!sidearm || !PoseArm(*rig, pose)))
                return original(body, flags);
            RestorePalette restore{ animation.Current, std::exchange(animation.Current, GPointer<MuzzleTransform>::Of(pose.data())) };
            // BLACK queues the skin and rigid models separately. Give both the same
            // pose for this draw, then restore the live actor before simulation resumes.
            struct RestoreSlots
            {
                Character& Body;
                GPointer<black::CharacterAttachments> Primary;
                decltype(Character::Accessories) Accessories;
                ~RestoreSlots()
                {
                    Body.Attachments = Primary;
                    Body.Accessories = Accessories;
                }
            } slots{ *body, body->Attachments, body->Accessories };
            auto& palette = palettes[slot][*buffer];
            AttachModels(*body, palette);
            if (prepared[slot] == restore.Saved && body->Attachments)
            {
                const auto free = std::ranges::find(body->Accessories, nullptr);
                auto& split = palette.Split;
                const auto weapon = slot < Capacity ? partners[slot].Weapon : body->Carried.Weapon->ID + 1;
                if (free != body->Accessories.end() && parts[weapon].Place(*body->Attachments, magazines[slot], palette.Model, split))
                {
                    body->Attachments = GPointer<black::CharacterAttachments>::Of(&split.Gun);
                    *free = GPointer<black::CharacterAttachments>::Of(&split.Clip);
                }
                else if (palette.Model.Complete && palette.Model.Source == body->Attachments->Weapon && !body->Attachments->Selected)
                {
                    split.Gun = *body->Attachments;
                    split.Gun.Weapon = palette.Model.Complete;
                    body->Attachments = GPointer<black::CharacterAttachments>::Of(&split.Gun);
                }
            }
            original(body, flags);
        });
    }
}
