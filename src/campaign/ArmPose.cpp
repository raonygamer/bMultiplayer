#include <multiplayer/campaign/ArmPose.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::campaign
{
    namespace
    {
        constexpr float UnitScale = 32767.f; ///< Signed normalized direction.
        constexpr float MetreScale = 8192.f; ///< 0.122 mm between representable wrist positions.

        /// @param a Base vector.
        /// @param b Direction.
        /// @param factor Multiplier.
        /// @return Base plus the displacement.
        Vector Add(Vector a, Vector b, float factor = 1.f) noexcept
        {
            return { a[0] + b[0] * factor, a[1] + b[1] * factor, a[2] + b[2] * factor };
        }

        /// @param a First vector.
        /// @param b Second vector.
        /// @return Scalar product.
        float Dot(Vector a, Vector b) noexcept
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        /// @param from Start of the displayed motion.
        /// @param peak Target that a newly arrived sample could cut short.
        /// @param next Incoming wrist and eye sample.
        /// @return Whether the barrel reverses while both hands are on the weapon.
        bool Reverses(const ArmPose& from, const ArmPose& peak, const ArmPose& next) noexcept
        {
            if (from.Released > 0.f || peak.Released > 0.f || next.Released > 0.f || from.Aiming != peak.Aiming || peak.Aiming != next.Aiming)
                return false;
            const auto start = from.View.Rotate(from.Gun.Forward);
            const auto turn = peak.View.Rotate(peak.Gun.Forward);
            const auto end = next.View.Rotate(next.Gun.Forward);
            return Dot(Add(turn, start, -1.f), Add(end, turn, -1.f)) < 0.f;
        }

        /// @param a First vector.
        /// @param b Second vector.
        /// @return Perpendicular axis.
        Vector Cross(Vector a, Vector b) noexcept
        {
            return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
        }

        /// @param value Axis to normalize.
        /// @return Whether the axis was usable.
        bool Normalize(Vector& value) noexcept
        {
            const float squared = Dot(value, value);
            if (!(squared > .00001f && squared < 4.f))
                return false;
            value = Add({}, value, 1.f / std::sqrt(squared));
            return true;
        }

        /// @param frame Joint with independent up and forward axes.
        /// @return False for a degenerate orientation.
        bool Complete(Joint& frame) noexcept
        {
            frame.Right = Cross(frame.Up, frame.Forward);
            if (!Normalize(frame.Right) || !Normalize(frame.Forward))
                return false;
            frame.Up = Cross(frame.Forward, frame.Right);
            return true;
        }

        /// @param joint Decoded pose or live animation.
        /// @return True for two finite, nearly orthogonal unit axes within reach of a view model.
        bool Valid(const Joint& joint) noexcept
        {
            return std::abs(Dot(joint.Up, joint.Up) - 1.f) < .04f && std::abs(Dot(joint.Forward, joint.Forward) - 1.f) < .04f &&
                   std::abs(Dot(joint.Up, joint.Forward)) < .04f && Dot(joint.Position, joint.Position) < 4.f;
        }

        /// @param frame Normalized orientation and translation.
        /// @return Signed fixed-point record.
        PackedJoint Pack(const Joint& frame) noexcept
        {
            PackedJoint result;
            result.Basis.Encode(frame);
            for (unsigned i = 0; i < 3; ++i)
                result.Position[i] = static_cast<std::int16_t>(std::round(frame.Position[i] * MetreScale));
            return result;
        }

        /// @param record Fixed-width wire sample.
        /// @param frame Reconstructed joint.
        /// @return Whether the sample is safe for the skinning palette.
        bool Unpack(const PackedJoint& record, Joint& frame) noexcept
        {
            for (unsigned i = 0; i < 3; ++i)
                frame.Position[i] = record.Position[i] / MetreScale;
            return Dot(frame.Position, frame.Position) < 4.f && record.Basis.Decode(frame);
        }
    }

    bool PackedBasis::Encode(const Joint& frame) noexcept
    {
        if (!Valid(Joint{ .Up = frame.Up, .Forward = frame.Forward }))
            return false;
        for (unsigned i = 0; i < 3; ++i)
        {
            Up[i] = static_cast<std::int16_t>(std::round(std::clamp(frame.Up[i], -1.f, 1.f) * UnitScale));
            Forward[i] = static_cast<std::int16_t>(std::round(std::clamp(frame.Forward[i], -1.f, 1.f) * UnitScale));
        }
        return true;
    }

    bool PackedBasis::Decode(Joint& frame) const noexcept
    {
        Joint rotation;
        for (unsigned i = 0; i < 3; ++i)
        {
            rotation.Up[i] = Up[i] / UnitScale;
            rotation.Forward[i] = Forward[i] / UnitScale;
        }
        if (!Valid(rotation) || !Complete(rotation))
            return false;
        rotation.Position = frame.Position;
        frame = rotation;
        return true;
    }

    Joint Joint::View(float yaw, float pitch) noexcept
    {
        constexpr float Radians = std::numbers::pi_v<float> / 180.f;
        const float x = std::sin(yaw * Radians), z = std::cos(yaw * Radians);
        const float y = std::sin(pitch * Radians), horizontal = std::cos(pitch * Radians);
        return { { z, 0, -x }, { -x * y, horizontal, -z * y }, { x * horizontal, y, z * horizontal } };
    }

    ViewFrame Joint::Sight(float yaw, float pitch, const Vector& eye) noexcept
    {
        const auto aim = View(yaw, pitch);
        return { aim.Right, aim.Up, aim.Forward, eye };
    }

    bool Joint::Adjust(ViewFrame& view) const noexcept
    {
        const auto offset = Add(Position, view[3], -1.f);
        // A camera can move within reach and roll. Only the accepted controls direct a shot.
        if (Forward != view[2] || !(Dot(offset, offset) <= 1.f) || !(std::abs(Dot(Right, Right) - 1.f) < .001f) ||
            !(std::abs(Dot(Up, Up) - 1.f) < .001f) || !(std::abs(Dot(Right, Up)) < .001f) ||
            !(std::abs(Dot(Right, Forward)) < .001f) || !(std::abs(Dot(Up, Forward)) < .001f) ||
            !(Dot(Cross(Right, Up), Forward) > .999f))
            return false;
        view = { Right, Up, Forward, Position };
        return true;
    }

    bool Joint::Orient(const std::array<float, 4>& value) noexcept
    {
        const auto [x, y, z, w] = value;
        const float norm = x * x + y * y + z * z + w * w;
        if (!(norm > .01f && norm < 9.f))
            return false;
        const float scale = 2.f / norm;
        Right = { 1.f - scale * (y * y + z * z), scale * (x * y + z * w), scale * (x * z - y * w) };
        Up = { scale * (x * y - z * w), 1.f - scale * (x * x + z * z), scale * (y * z + x * w) };
        Forward = { scale * (x * z + y * w), scale * (y * z - x * w), 1.f - scale * (x * x + y * y) };
        return true;
    }

    Vector Joint::Rotate(Vector local) const noexcept
    {
        return Add(Add(Add({}, Right, local[0]), Up, local[1]), Forward, local[2]);
    }

    Vector Joint::Inverse(Vector direction) const noexcept
    {
        return { Dot(Right, direction), Dot(Up, direction), Dot(Forward, direction) };
    }

    Joint Joint::Straighten() const noexcept
    {
        Joint result{ { Right[0], Up[0], Forward[0] }, { Right[1], Up[1], Forward[1] }, { Right[2], Up[2], Forward[2] } };
        result.Position = Add(Position, result.Rotate(Position), -1.f);
        return result;
    }

    Joint Joint::Transform(const Joint& child) const noexcept
    {
        return { Rotate(child.Right), Rotate(child.Up), Rotate(child.Forward), Add(Position, Rotate(child.Position)) };
    }

    Joint Joint::Blend(const Joint& from, const Joint& to, float t) noexcept
    {
        Joint result;
        for (unsigned i = 0; i < 3; ++i)
        {
            result.Position[i] = std::lerp(from.Position[i], to.Position[i], t);
            result.Up[i] = std::lerp(from.Up[i], to.Up[i], t);
            result.Forward[i] = std::lerp(from.Forward[i], to.Forward[i], t);
        }
        if (!Complete(result))
            return t < .5f ? from : to;
        return result;
    }

    bool ArmSample::Encode(const Player& player, const ArmPose& pose, std::uint64_t now) noexcept
    {
        if (!player.Weapon || !pose.Clock.Valid() || !Valid(pose.Gun) || !Valid(pose.Support) || !View.Encode(pose.View) || !Trigger.Encode(pose.Trigger))
            return false;
        Level = player.Level;
        Unit = player.Unit;
        Load = player.Load;
        Weapon = player.Weapon;
        Flags = (pose.Aiming ? Sights : 0) | (pose.Released > 0.f ? FreeHand : 0);
        Action = player.Stance & Player::Action;
        Time = static_cast<std::uint16_t>(now);
        Clock = pose.Clock;
        Gun = Pack(pose.Gun);
        Support = Pack(pose.Support);
        Magazine = Pack(Valid(pose.Magazine) ? pose.Magazine : Joint{});
        return true;
    }

    bool ArmSample::Decode(const Player& player, ArmPose& pose) const noexcept
    {
        if (!Weapon || !Clock.Valid() || Weapon != player.Weapon || Level != player.Level || Unit != player.Unit || Load != player.Load || (Flags & ~(Sights | FreeHand)) ||
            (Action & ~Player::Action) || (Action & (Action - 1)))
            return false;
        ArmPose result;
        if (!Unpack(Gun, result.Gun) || !Unpack(Support, result.Support) || !Unpack(Magazine, result.Magazine) || !View.Decode(result.View) || !Trigger.Decode(result.Trigger))
            return false;
        result.Aiming = (Flags & Sights) != 0;
        result.Action = Action;
        result.Clock = Clock;
        result.Raised = result.Aiming ? 1.f : 0.f;
        result.Released = (Flags & FreeHand) ? 1.f : 0.f;
        pose = result;
        return true;
    }

    bool ArmTrack::Push(const Player& player, const ArmSample& sample, std::uint64_t now) noexcept
    {
        ArmPose next;
        if (!sample.Decode(player, next))
            return false;
        const auto step = static_cast<std::uint16_t>(sample.Time - sent);
        const bool tracking = weapon == sample.Weapon && load == sample.Load && unit == sample.Unit && now - received <= 200;
        if (tracking && (!step || step >= 0x8000))
            return false;
        // Packets may bunch up. Start from the displayed pose, rather than
        // jumping to the previous target while it is still being approached.
        ArmPose displayed;
        const bool blend = tracking && step < 150 && Read(now, displayed);
        // At unequal frame rates the next sample can arrive just before the
        // muzzle peaks. Preserve the whole turning pose on the nearer tick.
        // Earlier arrivals keep the displayed pose so a burst cannot snap it.
        const auto elapsed = now - received;
        if (blend && elapsed < duration && elapsed * 2 >= duration && Reverses(previous, current, next))
            displayed = current;
        duration = blend ? std::clamp<std::uint16_t>(step, 8, 60) : 0;
        // The animation has already moved the wrists. Fade the additional
        // shoulder lift and grip constraints over the same transition.
        if (duration)
        {
            const auto follow = [step](float value, float target, float milliseconds)
            {
                const float change = step / milliseconds;
                return value + std::clamp(target - value, -change, change);
            };
            next.Raised = follow(current.Raised, next.Raised, 155.f);
            next.Released = follow(current.Released, next.Released, 140.f);
        }
        previous = blend ? displayed : next;
        current = next;
        weapon = sample.Weapon;
        load = sample.Load;
        unit = sample.Unit;
        received = now;
        sent = sample.Time;
        return true;
    }

    bool ArmTrack::Read(std::uint64_t now, ArmPose& pose) const noexcept
    {
        const auto elapsed = now - received;
        if (!weapon || elapsed > 200)
            return false;
        pose = current;
        if (elapsed < duration)
        {
            const auto t = static_cast<float>(elapsed) / duration;
            pose.View = Joint::Blend(previous.View, current.View, t);
            pose.Gun = Joint::Blend(previous.Gun, current.Gun, t);
            pose.Trigger = Joint::Blend(previous.Trigger, current.Trigger, t);
            pose.Support = Joint::Blend(previous.Support, current.Support, t);
            if (current.Clock.Clip == previous.Clock.Clip && current.Clock.Tick >= previous.Clock.Tick)
                pose.Clock.Tick = static_cast<std::uint16_t>(std::lerp(static_cast<float>(previous.Clock.Tick), static_cast<float>(current.Clock.Tick), t));
            else if (t < .5f)
                pose.Clock = previous.Clock;
            // The same locator switches from a falling magazine to the
            // replacement. Never interpolate the spent one back into the hand.
            const auto travel = Add(current.Magazine.Position, previous.Magazine.Position, -1.f);
            if (Dot(travel, travel) < .45f * .45f)
                pose.Magazine = Joint::Blend(previous.Magazine, current.Magazine, t);
            pose.Raised = std::lerp(previous.Raised, current.Raised, t);
            pose.Released = std::lerp(previous.Released, current.Released, t);
        }
        return true;
    }

    bool ArmTrack::Present(std::uint64_t now, const Joint& facing, ArmPose& pose) const noexcept
    {
        if (!Read(now, pose))
            return false;
        // Mixing the latest aim with older wrists loses the camera kick on
        // short shots. Keep the paired rotation for small differences. A
        // quick turn or a lost burst must still follow the soldier's body.
        constexpr float Follow = .9945219f; // cos(6 degrees)
        constexpr float Limit = .9612617f;  // cos(16 degrees)
        const float cosine = .5f * (Dot(facing.Right, pose.View.Right) + Dot(facing.Up, pose.View.Up) + Dot(facing.Forward, pose.View.Forward) - 1.f);
        const float alignment = std::clamp((cosine - Limit) / (Follow - Limit), 0.f, 1.f);
        const float freshness = std::clamp((160.f - static_cast<float>(now - received)) / 100.f, 0.f, 1.f);
        const float weight = alignment * freshness;
        if (weight < 1.f)
            pose.View = weight > 0.f ? Joint::Blend(facing, pose.View, weight) : facing;
        return true;
    }
}
