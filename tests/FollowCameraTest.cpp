#include <multiplayer/campaign/FollowCamera.hpp>
#include <runner/tests/Suite.hpp>

#include <cmath>
#include <limits>

namespace
{
    using namespace multiplayer;
    using campaign::FollowCamera;
    using campaign::Joint;
    using runner::tests::Suite;

    /// @return Unobstructed world for the entire camera arm.
    float Clear(const Vector&, const Vector&)
    {
        return 1.f;
    }

    /// BLACK expands a unit quaternion without normalizing it first. Include rolled and half-turn
    /// poses so every dominant component is exercised, including a wall-induced shoulder turn.
    void Projection()
    {
        for (float yaw : { -180.f, -121.f, 0.f, 119.f, 179.999f })
            for (float pitch : { -89.f, -16.f, 0.f, 43.f, 89.f })
                for (float roll : { 0.f, .35f, 1.8f, 3.14159f })
                {
                    const float c = std::cos(roll), s = std::sin(roll);
                    const auto basis = Joint::View(yaw, pitch).Transform({ { c, s, 0 }, { -s, c, 0 }, { 0, 0, 1 } });
                    const ViewFrame view = { basis.Right, basis.Up, basis.Forward, { -190.f, 17.f, 70.f } };
                    const auto rotation = FollowCamera::GetOrientation(view);
                    const auto [x, y, z, w] = rotation;
                    RUNNER_CHECK(std::abs(x * x + y * y + z * z + w * w - 1.f) < .000001f);
                    Joint recovered;
                    RUNNER_CHECK(recovered.Orient(rotation));
                    for (unsigned i = 0; i < 3; ++i)
                    {
                        RUNNER_CHECK(std::abs(basis.Right[i] - recovered.Right[i]) < .000001f);
                        RUNNER_CHECK(std::abs(basis.Up[i] - recovered.Up[i]) < .000001f);
                        RUNNER_CHECK(std::abs(basis.Forward[i] - recovered.Forward[i]) < .000001f);
                    }
                }
    }

    /// At every cardinal heading both shoulders move with the subject.
    void Angles()
    {
        for (float yaw : { -180.f, -90.f, 0.f, 90.f, 180.f })
        {
            FollowCamera follow;
            auto centre = Joint::View(yaw, 14.f);
            centre.Position = { 2.f, 3.f, -8.f };
            for (float sign : { 1.f, -1.f })
            {
                const auto camera = follow.Advance(centre, 250.f, sign > 0, Clear);
                RUNNER_CHECK(follow.ShowsBody());
                RUNNER_CHECK(camera.Forward == centre.Forward);
                auto delta = camera.Position;
                for (unsigned i = 0; i < 3; ++i)
                    delta[i] -= centre.Position[i];
                const auto local = centre.Inverse(delta);
                RUNNER_CHECK(local[0] * sign < -.6f && local[1] > .1f && local[2] < -1.5f);
                follow.Cycle();
            }
            RUNNER_CHECK(follow.GetMode() == FollowCamera::Mode::Eyes);
            const auto eyes = follow.Advance(centre, 0, false, Clear);
            RUNNER_CHECK(eyes.Position == centre.Position && !follow.ShowsBody());
            follow.Cycle();
            RUNNER_CHECK(follow.GetMode() == FollowCamera::Mode::Right);
        }
    }

    /// Only the upper corner hits the door. A centre trace would clip through it.
    void Door()
    {
        FollowCamera follow;
        const Joint eye;
        const auto full = follow.Advance(eye, 0, true, Clear);
        RUNNER_CHECK(follow.ShowsBody());
        const auto tight = follow.Advance(eye, 1, false, [](const Vector&, const Vector& point)
        {
            return point[0] < -.7f && point[1] > .2f ? .29f : 1.f;
        });
        RUNNER_CHECK(tight.Position[2] > -.50f && !follow.ShowsBody());
        const auto leaving = follow.Advance(eye, 5.f, false, Clear);
        RUNNER_CHECK(leaving.Position[2] < tight.Position[2] && leaving.Position[2] > -1.f);
        RUNNER_CHECK(!follow.ShowsBody());
        const auto open = follow.Advance(eye, 85.f, false, Clear);
        RUNNER_CHECK(follow.ShowsBody() && open.Position[2] > full.Position[2]);
        const auto other = follow.Advance(eye, 1.f, true, Clear);
        RUNNER_CHECK(other.Position == full.Position);
    }

    /// Keep the watched soldier visible between a wall and their raised weapon.
    void Wall()
    {
        FollowCamera follow;
        const Joint eye;
        for (float sign : { -1.f, 1.f })
        {
            const auto view = follow.Advance(eye, 16.f, true, [](const Vector&, const Vector& point)
            {
                return point[2] < -.5f ? -.5f / point[2] : 1.f;
            });
            RUNNER_CHECK(follow.ShowsBody());
            RUNNER_CHECK(view.Position[2] >= -.5f && view.Position[2] <= 0.f);
            RUNNER_CHECK(view.Position[0] * sign > .55f && view.Forward[0] * sign < -.4f);
            RUNNER_CHECK(std::abs(view.Inverse(view.Forward)[2] - 1.f) < .00001f);
            follow.Cycle();
        }
    }

    /// A remote turn arrives in one packet. Intermediate draws should advance
    /// smoothly without carrying stale movement over a change of subject.
    void Remote()
    {
        const auto start = Joint::View(179.f, 0.f);
        auto turn = Joint::View(-171.f, 0.f);
        turn.Position[1] = .16f;
        FollowCamera follow;
        follow.Advance(start, 0, true, Clear);
        auto last = start;
        for (unsigned frame = 0; frame < 6; ++frame)
        {
            const auto next = follow.Advance(turn, 8.f, false, Clear);
            RUNNER_CHECK(next.Forward[2] < -.97f);
            RUNNER_CHECK(std::abs(next.Forward[0] - turn.Forward[0]) < std::abs(last.Forward[0] - turn.Forward[0]));
            RUNNER_CHECK(std::abs(next.Forward[0] - last.Forward[0]) < .05f);
            RUNNER_CHECK(next.Position[1] > last.Position[1] && next.Position[1] < .29f);
            last = next;
        }
        FollowCamera slower;
        slower.Advance(start, 0, true, Clear);
        const auto other = slower.Advance(turn, 48.f, false, Clear);
        RUNNER_CHECK(std::abs(last.Forward[0] - other.Forward[0]) < .003f);
        RUNNER_CHECK(std::abs(last.Position[1] - other.Position[1]) < .003f);
        const auto blocked = follow.Advance(turn, 8.f, false, [&](const Vector& from, const Vector&)
        {
            RUNNER_CHECK(from == turn.Position);
            return 0.f;
        });
        RUNNER_CHECK(blocked.Position == turn.Position);
        RUNNER_CHECK(follow.Advance(start, 1.f, true, Clear).Forward == start.Forward);
    }

    /// Missing or invalid collision data cannot authorize a displaced camera.
    void Blocked()
    {
        FollowCamera follow;
        const Joint eye;
        for (float fraction : { 0.f, -1.f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN() })
        {
            follow.Advance(eye, 17.f, true, Clear);
            const auto result = follow.Advance(eye, 17.f, false, [fraction](const Vector&, const Vector&)
            {
                return fraction;
            });
            RUNNER_CHECK(result.Position == eye.Position && !follow.ShowsBody());
        }
    }

    const Suite Orientation(BRUNNER_TEST_NAME, "projection", Projection); ///< Render and culling axes agree.
    const Suite Motion(BRUNNER_TEST_NAME, "remote", Remote);              ///< Smoothed sight across packet boundaries.
    const Suite Sides(BRUNNER_TEST_NAME, "shoulders", Angles);            ///< Shoulder and eye views.
    const Suite Doorway(BRUNNER_TEST_NAME, "corners", Door);              ///< Obstruction and recovery.
    const Suite Cover(BRUNNER_TEST_NAME, "wall", Wall);                   ///< A shoulder still fits.
    const Suite Failures(BRUNNER_TEST_NAME, "invalid", Blocked);          ///< Failed probe.
}
