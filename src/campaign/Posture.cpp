#include <multiplayer/campaign/Posture.hpp>

#include <multiplayer/campaign/Grip.hpp>

#include <algorithm>
#include <array>
#include <cmath>

namespace multiplayer::campaign
{
    namespace
    {
        using black::MuzzleTransform;
        using black::WeaponBones;

        /// @param point Homogeneous point or axis.
        /// @return Components in character space.
        Vector XYZ(const black::Vector4& point) noexcept
        {
            return { point[0], point[1], point[2] };
        }

        /// @param from Parent position.
        /// @param to Child position.
        /// @return The offset from the parent to the child.
        Vector Difference(Vector from, Vector to) noexcept
        {
            return { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
        }

        /// @param point Starting joint.
        /// @param shift Displacement in character space.
        /// @return Translated position.
        Vector Move(Vector point, Vector shift) noexcept
        {
            return { point[0] + shift[0], point[1] + shift[1], point[2] + shift[2] };
        }

        /// @param joint Joint to move, preserving the fourth component of each row.
        /// @param rotation Rotation in character space.
        /// @param point New joint origin.
        void Place(MuzzleTransform& joint, const Swing& rotation, Vector point) noexcept
        {
            for (auto* axis : { &joint.Right, &joint.Up, &joint.Forward })
                std::ranges::copy(rotation.Apply(XYZ(*axis)), axis->begin());
            std::ranges::copy(point, joint.Position.begin());
        }
    }

    bool Posture::Follow(std::span<MuzzleTransform> pose, std::span<const std::int32_t> joints, Vector displacement) noexcept
    {
        const float squared = displacement[0] * displacement[0] + displacement[2] * displacement[2];
        if (!(squared > .002f * .002f && squared <= .7f * .7f) || joints.size() != WeaponBones::SoldierJoints)
            return false;
        // A partial detail map may alias joints. Never transform a shared matrix twice.
        constexpr unsigned Pelvis = 2;
        std::uint32_t touched = 0;
        for (unsigned i = Pelvis; i < joints.size(); ++i)
        {
            const auto index = static_cast<unsigned>(joints[i]);
            if (index >= pose.size() || index >= WeaponBones::SoldierJoints || (touched & (1u << index)))
                return false;
            touched |= 1u << index;
        }
        const auto point = [&](unsigned i)
        {
            return XYZ(pose[joints[i]].Position);
        };

        const auto centre = point(Pelvis);
        const float height = point(WeaponBones::Head)[1] - centre[1];
        if (!(height > .24f && height < 1.f))
            return false;

        // Shift weight at the pelvis and take the rest through the spine. Cap the
        // angle on low crouches instead of extending the neck or stretching the ribs.
        const float distance = std::sqrt(squared);
        const float sine = std::min(.55f, distance * .68f / height);
        const float ratio = sine / distance;
        const Vector vertical = { 0, 1, 0 };
        const Vector target = { displacement[0] * ratio, std::sqrt(1.f - sine * sine), displacement[2] * ratio };
        Swing bend;
        if (!bend.Fit(vertical, target))
            return false;
        Vector shift{ displacement[0] * .32f, 0.f, displacement[2] * .32f };

        // Lower the pelvis just enough for the outside leg to reach its old ankle.
        constexpr unsigned Legs = WeaponBones::Head + 1;
        static_assert(Legs + 8 == WeaponBones::SoldierJoints);
        const auto length = [](Vector v)
        {
            return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        };
        for (unsigned i = Legs; i < joints.size(); i += 4)
        {
            const auto ankle = point(i + 2);
            const float reach = length(Difference(point(i), point(i + 1))) + length(Difference(point(i + 1), ankle)) - .006f;
            const auto leg = Difference(ankle, Move(point(i), shift));
            const float rise = std::sqrt(std::max(0.f, reach * reach - leg[0] * leg[0] - leg[2] * leg[2]));
            shift[1] = std::max(-.09f, shift[1] + std::min(0.f, rise - leg[1]));
        }

        std::array<Limb, 2> legs;
        for (unsigned n = 0; n < legs.size(); ++n)
        {
            const auto i = Legs + n * 4;
            const auto hip = point(i), knee = point(i + 1), ankle = point(i + 2);
            if (!legs[n].Reach(Move(hip, shift), Move(knee, shift), Move(ankle, shift), ankle, Difference(hip, knee)))
                return false;
        }

        const auto pivot = Move(centre, shift);
        for (unsigned i = Pelvis; i <= WeaponBones::Head; ++i)
            Place(pose[joints[i]], bend, Move(pivot, bend.Apply(Difference(centre, point(i)))));
        for (unsigned n = 0; n < legs.size(); ++n)
        {
            const auto i = Legs + n * 4;
            const auto& leg = legs[n];
            Place(pose[joints[i]], leg.Upper, Move(point(i), shift));
            Place(pose[joints[i + 1]], leg.Lower, leg.Hinge);
            const auto correction = Difference(point(i + 2), leg.End);
            std::ranges::copy(leg.End, pose[joints[i + 2]].Position.begin());
            std::ranges::copy(Move(point(i + 3), correction), pose[joints[i + 3]].Position.begin());
        }
        return true;
    }
}
