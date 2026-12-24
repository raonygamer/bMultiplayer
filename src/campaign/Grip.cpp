#include <multiplayer/campaign/Grip.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param a First vector.
        /// @param b Second vector.
        /// @return First minus second.
        Vector Subtract(Vector a, Vector b) noexcept
        {
            return { a[0] - b[0], a[1] - b[1], a[2] - b[2] };
        }

        /// @param a Origin.
        /// @param b Direction.
        /// @param scale Signed scale.
        /// @return Origin plus the scaled direction.
        Vector Offset(Vector a, Vector b, float scale) noexcept
        {
            return { a[0] + b[0] * scale, a[1] + b[1] * scale, a[2] + b[2] * scale };
        }

        /// @param a First vector.
        /// @param b Second vector.
        /// @return Scalar product.
        float Dot(Vector a, Vector b) noexcept
        {
            return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
        }

        /// @param a First vector.
        /// @param b Second vector.
        /// @return Perpendicular scaled by the signed area.
        Vector Cross(Vector a, Vector b) noexcept
        {
            return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
        }
    }

    Vector SupportPath::Follow(Vector target, bool changing, std::uint64_t now) noexcept
    {
        const auto elapsed = now - last;
        const bool constrain = last && elapsed < 150 && (changing || reaching);
        last = now;
        reaching = changing;
        if (constrain)
        {
            const auto travel = Subtract(target, hand);
            const float length = Dot(travel, travel);
            // Allow a full forearm stroke in 80 ms, including the last
            // frame of insertion, without teleporting across the torso.
            const float limit = static_cast<float>(elapsed) * .0032f;
            if (length > limit * limit)
            {
                reaching = true;
                target = Offset(hand, travel, limit / std::sqrt(length));
            }
        }
        hand = target;
        return hand;
    }

    bool Swing::Fit(Vector from, Vector to) noexcept
    {
        const float product = std::sqrt(Dot(from, from) * Dot(to, to));
        if (!(product > .00001f && product < 4.f))
            return false;
        const float denominator = 1.f + Dot(from, to) / product;
        if (!(denominator > .0001f))
            return false;
        cross = Offset({}, Cross(from, to), 1.f / product);
        factor = 1.f / denominator;
        return true;
    }

    Vector Swing::Apply(Vector axis) const noexcept
    {
        const auto delta = Cross(cross, axis);
        return Offset(Offset(axis, delta, 1.f), Cross(cross, delta), factor);
    }

    bool Grip::Reach(Vector shoulder, Vector elbow, Vector wrist, Vector destination, Vector pole) noexcept
    {
        const auto upper = Subtract(elbow, shoulder);
        const auto lower = Subtract(wrist, elbow);
        const float a = std::sqrt(Dot(upper, upper));
        const float b = std::sqrt(Dot(lower, lower));
        const auto chord = Subtract(destination, shoulder);
        const float wanted = std::sqrt(Dot(chord, chord));
        if (!(a > .05f && a < .65f && b > .05f && b < .65f && wanted > .001f && wanted < 3.f))
            return false;
        // Keep a little bend at full reach. A straight arm changes the elbow
        // plane discontinuously when the weapon crosses the reach boundary.
        const float distance = std::clamp(wanted, std::abs(a - b) + .012f, a + b - .006f);
        const auto direction = Offset({}, chord, 1.f / wanted);
        const float along = (a * a - b * b + distance * distance) / (2.f * distance);
        auto bend = Offset(pole, direction, -Dot(pole, direction));
        if (Dot(bend, bend) < .0001f)
            bend = Offset(upper, direction, -Dot(upper, direction));
        const float length = Dot(bend, bend);
        if (!(length > .00001f))
            return false;
        Wrist = Offset(shoulder, direction, distance);
        Elbow = Offset(Offset(shoulder, direction, along), bend, std::sqrt(std::max(0.f, a * a - along * along) / length));
        return Upper.Fit(upper, Subtract(Elbow, shoulder)) && Lower.Fit(lower, Subtract(Wrist, Elbow));
    }

    bool Grip::Solve(Vector shoulder, Vector elbow, Vector wrist, Vector firing, Vector right, Vector up, Vector forward) noexcept
    {
        // The shared rifle idle puts the support wrist about 31 cm ahead
        // of the trigger hand. Ease off as the animation releases the barrel
        // for a reload, strike or throw.
        const auto spread = Subtract(wrist, firing);
        const auto rest = Offset(Offset(Offset(spread, right, -.124f), up, -.052f), forward, -.311f);
        // During insertion the support hand travels straight up under the
        // rifle's magazine. Preserve that stroke under the pistol grip.
        const float lift = std::clamp(-Dot(rest, up) - .04f, 0.f, .18f);
        const auto release = Offset(rest, up, lift);
        const float error = Dot(release, release);
        if (!(error < .32f * .32f))
            return false;
        const float t = std::min(1.f, (.32f - std::sqrt(error)) / .24f);
        const float weight = t * t * (3.f - 2.f * t);
        const auto target = Offset(Offset(Offset(firing, right, .105f), up, -.022f - lift * .65f), forward, .02f);
        Wrist = Offset(wrist, Subtract(target, wrist), weight);

        // Intersect the two spheres centred at the shoulder and the new
        // wrist. Project the old bend onto this circle to keep its side.
        const auto upper = Subtract(elbow, shoulder);
        const auto lower = Subtract(wrist, elbow);
        const auto chord = Subtract(Wrist, shoulder);
        const float distance = Dot(chord, chord);
        if (!(distance > .0001f && distance < 1.f))
            return false;
        const float along = (Dot(upper, upper) - Dot(lower, lower) + distance) / (2.f * distance);
        const float radius = Dot(upper, upper) - along * along * distance;
        auto bend = Offset(upper, up, -.20f * weight);
        bend = Offset(bend, chord, -Dot(bend, chord) / distance);
        const float length = Dot(bend, bend);
        if (!(radius > 0.f && length > .00001f))
            return false;
        Elbow = Offset(Offset(shoulder, chord, along), bend, std::sqrt(radius / length));
        return Upper.Fit(upper, Subtract(Elbow, shoulder)) && Lower.Fit(lower, Subtract(Wrist, Elbow)) &&
               Hand.Fit(forward, Offset(forward, right, -.65f * weight));
    }
}
