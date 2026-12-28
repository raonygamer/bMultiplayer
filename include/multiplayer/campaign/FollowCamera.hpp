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

        /// Settle onto the shoulder without travelling through scenery.
        /// @param eye Interpolated head and sight axes.
        /// @param elapsed Milliseconds since the preceding draw.
        /// @param cut A different subject, placement or world invalidated the previous pose.
        /// @param distance First hit fraction from the eye to a probe, one when unobstructed.
        /// @return Camera pose for this draw.
        Joint Advance(const Joint& eye, float elapsed, bool cut, auto&& distance)
        {
            if (mode == Mode::Eyes)
            {
                outside = false;
                return eye;
            }
            // BLACK projects the positive camera X axis to screen left.
            const float shoulder = mode == Mode::Left ? .64f : -.64f;
            lateral = cut ? shoulder : std::lerp(lateral, shoulder, 1.f - std::exp(-.022f * elapsed));
            constexpr float Arm = 1.88f;
            const auto offset = eye.Rotate({ lateral, .13f, -Arm });
            auto end = eye.Position;
            for (unsigned i = 0; i < 3; ++i)
                end[i] += offset[i];
            const auto trace = [&](const Vector& point)
            {
                const float hit = distance(eye.Position, point);
                if (!(hit > 0.f) || !std::isfinite(hit))
                    return 0.f;
                return hit >= 1.f ? 1.f : std::max(0.f, hit - .13f / Arm);
            };
            // The centre alone can clear the edge of a door while a corner
            // of the near plane sees through it. Cover both diagonals.
            float limit = trace(end);
            for (float x : { -.18f, .18f })
                for (float y : { -.12f, .12f })
                    if (limit > 0.f)
                    {
                        auto corner = end;
                        for (unsigned i = 0; i < 3; ++i)
                            corner[i] += x * eye.Right[i] + y * eye.Up[i];
                        limit = std::min(limit, trace(corner));
                    }
            // Obstructions shorten the arm immediately. On clearing one,
            // allow the camera to extend slowly and avoid toggling the model
            // every frame against a column.
            reach = cut ? limit : std::min(limit, std::lerp(reach, limit, 1.f - std::exp(-.009f * elapsed)));
            outside = reach > (outside && !cut ? .49f : .56f);
            auto view = eye;
            for (unsigned i = 0; i < 3; ++i)
                view.Position[i] += reach * offset[i];
            return view;
        }

    private:
        Mode mode = Mode::Right; ///< Requested view.
        float lateral = -.64f;   ///< Shoulder offset in metres.
        float reach = 1.f;       ///< Safe fraction of the desired displacement.
        bool outside = false;    ///< The subject fits between the camera and the aim point.
    };
}
