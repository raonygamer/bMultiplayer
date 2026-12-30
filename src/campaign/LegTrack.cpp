#include <multiplayer/campaign/LegTrack.hpp>

#include <foundry/game/Kinematics.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param from Start of the segment.
        /// @param to End of the segment.
        /// @return Direction including the length.
        Vector Segment(Vector from, Vector to) noexcept
        {
            return { to[0] - from[0], to[1] - from[1], to[2] - from[2] };
        }

        /// @param first First point or direction.
        /// @param second Second point or direction.
        /// @return Squared length of the difference.
        float DistanceSquared(const Vector& first, const Vector& second) noexcept
        {
            const auto d = Segment(first, second);
            return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        }

        /// @param joint Animated orientation.
        /// @param adjustment Rotation from the limb solve.
        void Rotate(Joint& joint, const foundry::game::Swing& adjustment) noexcept
        {
            joint.Right = adjustment.Apply(joint.Right);
            joint.Up = adjustment.Apply(joint.Up);
            joint.Forward = adjustment.Apply(joint.Forward);
        }

        /// Blend only the twist around a solved bone, keeping its endpoints fixed.
        /// @param joint Solved joint.
        /// @param next Solved child position.
        /// @param last Previous joint.
        /// @param child Previous child.
        /// @param weight Portion of the step covered.
        void Twist(Joint& joint, const Vector& next, Joint last, const Joint& child, float weight) noexcept
        {
            foundry::game::Swing follow;
            if (follow.Fit(Segment(last.Position, child.Position), Segment(joint.Position, next)))
            {
                Rotate(last, follow);
                last.Position = joint.Position;
                joint = Joint::Blend(last, joint, weight);
            }
        }
    }

    bool LegTrack::Follow(Pose& leg, float time, float speed) noexcept
    {
        const float elapsed = time - sampled;
        sampled = time;
        if (elapsed == 0.f)
        {
            leg = previous;
            return true;
        }
        // SH_AR_S_MOV can switch the leading foot as a wall redirects the
        // player. Leave normal swings alone, including the fast return step
        // of a run. At a stop, allow one boot length in about 70 ms.
        const float limit = elapsed * (3.6f + std::min(speed, 5.f));
        // A pivot around a planted foot can cover very little ground while
        // snapping the whole boot sideways. Measure the change of its axes
        // at a shin's length, using the same limit as the step.
        const auto& a = previous.Ankle;
        const auto& b = leg.Ankle;
        constexpr float Shin = .4f;
        const float turn = std::max({ DistanceSquared(a.Right, b.Right), DistanceSquared(a.Up, b.Up), DistanceSquared(a.Forward, b.Forward) });
        const float travel = std::max({ DistanceSquared(a.Position, b.Position), DistanceSquared(previous.Toe.Position, leg.Toe.Position), turn * Shin * Shin });
        bool changed = false;
        if (elapsed > 0.f && elapsed < .15f && travel > limit * limit)
        {
            const float weight = limit / std::sqrt(travel);
            const auto ankle = Joint::Blend(previous.Ankle, leg.Ankle, weight);
            const auto from = Segment(previous.Hip.Position, previous.Knee.Position);
            auto pole = Segment(leg.Hip.Position, leg.Knee.Position);
            for (unsigned i = 0; i < 3; ++i)
                pole[i] = std::lerp(from[i], pole[i], weight);
            foundry::game::Limb chain;
            if (chain.Reach(leg.Hip.Position, leg.Knee.Position, leg.Ankle.Position, ankle.Position, pole))
            {
                const auto boot = leg.Ankle.Inverse(Segment(leg.Ankle.Position, leg.Toe.Position));
                const auto tip = ankle.Rotate(boot);
                // Native blended axes are not quite unit length.
                const float length = DistanceSquared({}, tip);
                const float scale = length > .0001f ? std::sqrt(DistanceSquared(leg.Ankle.Position, leg.Toe.Position) / length) : 1.f;
                Rotate(leg.Hip, chain.Upper);
                Rotate(leg.Knee, chain.Lower);
                leg.Knee.Position = chain.Hinge;
                Twist(leg.Hip, chain.Hinge, previous.Hip, previous.Knee, weight);
                Twist(leg.Knee, chain.End, previous.Knee, previous.Ankle, weight);
                leg.Ankle = ankle;
                leg.Ankle.Position = chain.End;
                leg.Toe = Joint::Blend(previous.Toe, leg.Toe, weight);
                for (unsigned i = 0; i < 3; ++i)
                    leg.Toe.Position[i] = chain.End[i] + tip[i] * scale;
                changed = true;
            }
        }
        previous = leg;
        return changed;
    }
}
