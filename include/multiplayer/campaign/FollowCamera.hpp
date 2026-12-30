#pragma once

#include <multiplayer/campaign/ArmPose.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    /// A downed participant's camera, relative to the same pose as the visible soldier.
    class FollowCamera
    {
    public:
        /// Three views selected with the current fire binding.
        enum class Mode
        {
            Right, ///< Look past the right shoulder.
            Left,  ///< Look past the left shoulder.
            Eyes,  ///< Look directly along the watched player's aim.
        };

        /// Cycle the preferred view, even while a wall forces a close view.
        void Cycle() noexcept
        {
            mode = mode == Mode::Right ? Mode::Left : mode == Mode::Left ? Mode::Eyes
                                                                         : Mode::Right;
        }

        /// @return Current preference, independent of obstruction.
        Mode GetMode() const noexcept
        {
            return mode;
        }

        /// @return True if there is room to draw the observed actor.
        bool ShowsBody() const noexcept
        {
            return outside;
        }

        /// @param view Orthonormal right, up, forward and eye returned by the follow camera.
        /// @return Unit rotation in BLACK's XYZW order.
        /// @note USA 0x135C0 reconstructs the camera axes with the same products as Joint::Orient.
        static std::array<float, 4> GetOrientation(const ViewFrame& view) noexcept
        {
            const auto& [right, up, forward, eye] = view;
            const float trace = right[0] + up[1] + forward[2];
            if (trace > 0.f)
            {
                const float scale = 2.f * std::sqrt(1.f + trace);
                return { (up[2] - forward[1]) / scale, (forward[0] - right[2]) / scale, (right[1] - up[0]) / scale, scale * .25f };
            }

            // At a half turn the scalar part vanishes. Recover the largest
            // axis component first so the divisor stays away from zero.
            unsigned i = right[0] > up[1] ? 0 : 1;
            if (forward[2] > view[i][i])
                i = 2;
            const unsigned j = (i + 1) % 3;
            const unsigned k = (i + 2) % 3;
            const float scale = 2.f * std::sqrt(1.f + view[i][i] - view[j][j] - view[k][k]);
            std::array<float, 4> result;
            result[i] = scale * .25f;
            result[j] = (view[i][j] + view[j][i]) / scale;
            result[k] = (view[i][k] + view[k][i]) / scale;
            result[3] = (view[j][k] - view[k][j]) / scale;
            return result;
        }

        /// Settle onto the shoulder without travelling through scenery.
        /// @param subject Interpolated head and sight axes.
        /// @param elapsed Milliseconds since the preceding draw.
        /// @param cut A different subject, placement or world invalidated the previous pose.
        /// @param distance First hit fraction from the eye to a probe, one when unobstructed.
        /// @return Camera pose for this draw.
        Joint Advance(const Joint& subject, float elapsed, bool cut, auto&& distance)
        {
            // The server receives aim in steps even when the actor walks every
            // draw. Filter the pivot before the boom, never the collision result.
            if (cut || !tracking)
                pivot = subject;
            else
            {
                const auto facing = pivot.Inverse(subject.Forward);
                const float turn = std::clamp(1.f - facing[2], 0.f, 1.f);
                const float blend = -std::expm1(-elapsed * (.034f + .086f * turn));
                pivot = Joint::Blend(pivot, subject, facing[2] < -.9f ? 1.f : blend);
            }
            tracking = true;
            const auto& eye = pivot;
            if (mode == Mode::Eyes)
            {
                outside = false;
                auto view = eye;
                view.Position = subject.Position;
                return view;
            }
            // BLACK projects the positive camera X axis to screen left.
            const float shoulder = mode == Mode::Left ? .64f : -.64f;
            lateral = cut ? shoulder : std::lerp(lateral, shoulder, 1.f - std::exp(-.022f * elapsed));
            constexpr float Arm = 1.88f;
            // Test the whole near plane. A centre ray alone can slip
            // through a doorway with a corner still inside the wall.
            const auto sweep = [&](const Joint& frame, float margin)
            {
                float limit = 1.f;
                const auto trace = [&](float x, float y)
                {
                    if (limit <= 0.f)
                        return;
                    auto point = frame.Position;
                    for (unsigned i = 0; i < 3; ++i)
                        point[i] += x * frame.Right[i] + y * frame.Up[i];
                    const float hit = distance(subject.Position, point);
                    if (!(hit > 0.f) || !std::isfinite(hit))
                        limit = 0.f;
                    else if (hit < 1.f)
                        limit = std::min(limit, std::max(0.f, hit - margin));
                };
                trace(0, 0);
                for (float x : { -.18f, .18f })
                    for (float y : { -.12f, .12f })
                        trace(x, y);
                return limit;
            };
            auto view = eye;
            const auto offset = eye.Rotate({ lateral, .13f, -Arm });
            for (unsigned i = 0; i < 3; ++i)
                view.Position[i] += offset[i];
            const float limit = sweep(view, .13f / Arm);
            reach = cut ? limit : std::min(limit, std::lerp(reach, limit, 1.f - std::exp(-.009f * elapsed)));
            for (unsigned i = 0; i < 3; ++i)
                view.Position[i] = std::lerp(subject.Position[i], view.Position[i], reach);

            // Back against cover, slide along the shoulder instead of
            // retracting into the skull. Turn towards the weapon so the
            // watched player stays in frame as they raise their sights.
            const float depth = reach * Arm;
            const float slide = std::clamp((1.25f - depth) / .8f, 0.f, 1.f);
            float side = lateral * reach;
            if (slide > 0.f && (limit < 1.f || outside))
            {
                const float x = std::lerp(side, lateral * .95f, slide);
                // Leave room for the near plane to turn away from the wall.
                const float back = std::max(0.f, depth - .42f * slide);
                const float z = back + .38f;
                const float length = std::sqrt(z * z + x * x * slide * slide);
                const float sine = -x * slide / length;
                const float cosine = z / length;
                const auto candidate = eye.Transform({ { cosine, 0, -sine }, { 0, 1, 0 }, { sine, 0, cosine }, { x, .13f, -back } });
                if (sweep(candidate, .15f) == 1.f)
                {
                    view = candidate;
                    side = x;
                }
            }
            const float clearance = outside && !cut ? .48f : .55f;
            outside = side * side + depth * depth > clearance * clearance;
            return view;
        }

    private:
        Joint pivot;             ///< Filtered remote pose in world space.
        bool tracking = false;   ///< A previous draw supplied a pivot.
        Mode mode = Mode::Right; ///< Requested view.
        float lateral = -.64f;   ///< Shoulder offset in metres.
        float reach = 1.f;       ///< Safe fraction of the desired displacement.
        bool outside = false;    ///< The subject fits between the camera and the aim point.
    };
}
