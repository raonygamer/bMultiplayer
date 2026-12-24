#include <multiplayer/campaign/Actors.hpp>

#include <multiplayer/campaign/Grip.hpp>
#include <multiplayer/campaign/Life.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/black/Display.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Weapon.hpp>

#include <algorithm>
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

        /// @param value Homogeneous point or axis in model space.
        /// @return Spatial components.
        Vector XYZ(const black::Vector4& value) noexcept
        {
            return { value[0], value[1], value[2] };
        }

        /// @param frame Bone to reorient without changing its homogeneous lanes.
        /// @param swing Shortest rotation into the new pose.
        void Turn(MuzzleTransform& frame, const Swing& swing) noexcept
        {
            for (auto* axis : { &frame.Right, &frame.Up, &frame.Forward })
                std::ranges::copy(swing.Apply(XYZ(*axis)), axis->begin());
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

    void Actors::InstallView(foundry::HookGroup& hooks, const Life& life)
    {
        if (!Character::Submit)
            return;
        hooks.HookFunction(Character::Submit, [this, &life](auto& original, GPointer<Character> body, std::uint32_t flags)
        {
            if (!body)
                return original(body, flags);
            std::size_t slot = PartnerSlot(body->Object.Key);
            if (slot < Capacity)
            {
                if (life.Watching() == slot || Inside(*body))
                    return;
                const auto& partner = partners[slot];
                if (partner.Body != body || !partner.Model || !partner.Sidearm)
                    return original(body, flags);
            }
            else
            {
                if (!active || body->Type == Character::Player || !body->Brain || body->Brain->Index >= protocol::NPCCount)
                    return original(body, flags);
                slot = Capacity + body->Brain->Index;
                const auto held = body->Carried.Weapon;
                if (!palettes[slot] || !body->Brain->IsRunning() || body->Brain->Body != body || !held || !held->Definition || !IsSidearm(held->Definition->Name))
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
            if (!PoseArm(*rig, pose))
                return original(body, flags);
            RestorePalette restore{ animation.Current, std::exchange(animation.Current, GPointer<MuzzleTransform>::Of(pose.data())) };
            original(body, flags);
        });
    }
}
