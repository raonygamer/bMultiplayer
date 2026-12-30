#include <multiplayer/campaign/Locomotion.hpp>
#include <multiplayer/session/Prediction.hpp>

#include <runner/tests/Suite.hpp>

#include <cmath>
#include <limits>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::protocol;
    using runner::tests::Suite;

    /// Any orientation and stick combination must respect the simulation's speed bound.
    void Stick()
    {
        Controls pad;
        using campaign::Locomotion;
        constexpr float Settle = 6.f;
        RUNNER_CHECK(!Locomotion{}.Advance(pad, Settle).Speed);
        for (int heading = -180; heading <= 180; heading += 5)
        {
            pad.Yaw = float(heading);
            for (int x = -8; x <= 8; ++x)
                for (int z = -8; z <= 8; ++z)
                {
                    pad.Strafe = x / 8.f;
                    pad.Forward = z / 8.f;
                    const auto plan = Locomotion{}.Advance(pad, Settle);
                    RUNNER_CHECK(plan.Speed <= 4.5f && !plan.Direction[1]);
                    const auto length = std::hypot(plan.Direction[0], plan.Direction[2]);
                    RUNNER_CHECK(std::abs(length - (x || z ? 1.f : 0.f)) < .0001f);
                }
        }
        pad = {};
        pad.Strafe = 1;
        RUNNER_CHECK(Locomotion{}.Advance(pad, Settle).Direction[0] == -1);
        pad.Yaw = 90;
        RUNNER_CHECK(Locomotion{}.Advance(pad, Settle).Direction[2] > .999f);
        pad.Forward = 1;
        pad.Buttons = Controls::Crouch;
        RUNNER_CHECK(Locomotion{}.Advance(pad, Settle).Speed == 2.f);
        const auto diagonal = Locomotion{}.Advance(pad, Settle);
        RUNNER_CHECK(std::abs(diagonal.Direction[0] - 3.f * diagonal.Direction[2]) < .0001f);
        pad.Forward = 0;
        RUNNER_CHECK(Locomotion{}.Advance(pad, Settle).Speed == 1.f);
        pad.Buttons |= Controls::Aim;
        RUNNER_CHECK(Locomotion{}.Advance(pad, Settle).Speed == 1.f);
        pad.Buttons = Controls::Aim;
        RUNNER_CHECK(Locomotion{}.Advance(pad, Settle).Speed == 4.5f);
        pad.Strafe = 0;
        pad.Forward = -.5f;
        RUNNER_CHECK(Locomotion{}.Advance(pad, Settle).Speed == 2.75f);
        pad.Buttons = Controls::Menu;
        RUNNER_CHECK(!Locomotion{}.Advance(pad, Settle).Speed);
    }

    /// The transition uses a single acceleration budget, including on diagonals.
    void Transition()
    {
        campaign::Locomotion motion;
        Controls pad;
        pad.Forward = pad.Strafe = 1.f;
        const auto near = [](float a, float b)
        {
            return std::abs(a - b) < .0001f;
        };
        RUNNER_CHECK(near(motion.Advance(pad, 1.f).Speed, .8f));
        RUNNER_CHECK(near(motion.Advance(pad, .5f).Speed, 1.2f));
        pad.Strafe = 0;
        RUNNER_CHECK(motion.Advance(pad, 6.f).Speed == 4.5f);
        pad.Buttons = Controls::Crouch;
        RUNNER_CHECK(motion.Advance(pad, 1.f).Speed == 2.f);
        pad.Buttons = 0;
        pad.Yaw = 90.f;
        const auto rise = motion.Advance(pad, 1.f);
        RUNNER_CHECK(near(rise.Speed, 2.8f) && near(rise.Direction[0], 1.f));
        pad.Forward = -1.f;
        RUNNER_CHECK(near(motion.Advance(pad, 1.f).Speed, 2.f));
        pad.Forward = 0;
        RUNNER_CHECK(near(motion.Advance(pad, 1.f).Speed, 1.2f));
        RUNNER_CHECK(!motion.Advance(pad, 2.f).Speed);
        pad.Strafe = 1;
        RUNNER_CHECK(motion.Advance(pad, 1.f).Speed > 0);
        pad.Buttons = Controls::Menu;
        RUNNER_CHECK(!motion.Advance(pad, 1.f).Speed);
        pad.Buttons = 0;
        RUNNER_CHECK(near(motion.Advance(pad, 1.f).Speed, .8f));
        RUNNER_CHECK(!motion.Advance(pad, std::numeric_limits<float>::quiet_NaN()).Speed);
        RUNNER_CHECK(near(motion.Advance(pad, 1.f).Speed, .8f));
    }

    /// The command decoder excludes pose packets and impossible axes before dispatch.
    void InputFields()
    {
        Buffer buffer = {};
        Input command;
        const auto valid = [&]
        {
            Write(buffer, 0, command);
            return Validate(Kind::Controls, Bytes(buffer).first(sizeof(command)));
        };
        RUNNER_CHECK(valid());
        RUNNER_CHECK(!Validate(Kind::Controls, Bytes(buffer).first(StateSize)));
        RUNNER_CHECK(!Validate(Kind::Controls, Bytes(buffer).first(sizeof(command) - 1)));
        for (auto* field : { &command.Pad.Strafe, &command.Pad.Forward, &command.Pad.Yaw, &command.Pad.Pitch })
        {
            for (auto value : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -1000.f, 1000.f })
            {
                *field = value;
                RUNNER_CHECK(!valid());
            }
            *field = 0;
        }
        command.Pad.Strafe = 1.01f;
        RUNNER_CHECK(!valid());
        command.Pad.Strafe = -1.f;
        command.Pad.Pitch = 90.01f;
        RUNNER_CHECK(!valid());
        command.Pad.Pitch = -90.f;
        command.Pad.Yaw = 180.05f;
        RUNNER_CHECK(!valid());
        command.Pad.Yaw = 180;
        RUNNER_CHECK(valid());
        command.Pad.Buttons = Controls::Trigger | Controls::Reload;
        RUNNER_CHECK(!valid());
        command.Pad.Buttons = UINT16_MAX;
        RUNNER_CHECK(!valid());
        command.Pad.Buttons = Controls::Aim | Controls::Trigger | Controls::Crouch;
        RUNNER_CHECK(valid());
        command.Phase = static_cast<Readiness>(4);
        RUNNER_CHECK(!valid());
        command.Phase = Readiness::Active;
        command.Reserved[1] = 1;
        RUNNER_CHECK(!valid());
        RUNNER_CHECK(!Validate(Kind::Name, {}));
        RUNNER_CHECK(!Validate(Kind::Name, Bytes(buffer).first(64)));
        RUNNER_CHECK(!Validate(Kind::Name, Bytes(buffer).first(1)));
    }

    /// Corrections never roll back new movement or apply a placement twice.
    void Reconcile()
    {
        session::Prediction prediction;
        Feedback reply;
        reply.Feet = { 3, 4, 5 };
        reply.Yaw = 44.f;
        RUNNER_CHECK(!prediction.Compare(reply));
        reply.Placement = UINT32_MAX;
        reply.Health = 1200;
        auto first = prediction.Compare(reply);
        RUNNER_CHECK(first && first->Point == reply.Feet && first->Yaw == 44.f);
        prediction.Applied(*first);
        RUNNER_CHECK(!prediction.Compare(reply));
        prediction.Record(10, { 4, 4, 5 });
        prediction.Record(20, { 5, 4, 5 });
        reply.Command = 10;
        const auto step = prediction.Compare(reply);
        RUNNER_CHECK(step && !step->Placement && step->Point[0] == -1);
        prediction.Applied(*step);
        reply.Command = 20;
        reply.Feet[0] = 4;
        RUNNER_CHECK(!prediction.Compare(reply));
        reply.Feet[0] += .02f;
        RUNNER_CHECK(!prediction.Compare(reply));
        reply.Feet[0] += .2f;
        const auto small = prediction.Compare(reply);
        RUNNER_CHECK(small && small->Point[0] > 0 && small->Point[0] < .2f);
        reply.Placement = 1;
        reply.Health = 0;
        RUNNER_CHECK(!prediction.Compare(reply));
        reply.Health = 750;
        const auto rescue = prediction.Compare(reply);
        RUNNER_CHECK(rescue && rescue->Placement == 1);
        prediction.Applied(*rescue);
        RUNNER_CHECK(!prediction.Compare(reply));
        reply.Placement = UINT32_MAX;
        RUNNER_CHECK(!prediction.Compare(reply));
        reply.Placement = 1;
        for (unsigned i = 21; i < 120; ++i)
            prediction.Record(i, {});
        RUNNER_CHECK(!prediction.Compare(reply));
    }

    /// Reject stale layouts, invalid epochs, nonfinite results and the wrong transport.
    void FeedbackFields()
    {
        Buffer buffer = {};
        Feedback update;
        const auto valid = [&]
        {
            Write(buffer, 0, update);
            return Validate(Kind::Correction, Bytes(buffer).first(sizeof(update)));
        };
        RUNNER_CHECK(!valid());
        update.Unit = 1;
        RUNNER_CHECK(!valid());
        update.Attempt = 1;
        RUNNER_CHECK(valid());
        update.Health = 1;
        RUNNER_CHECK(!valid());
        update.Placement = 4;
        RUNNER_CHECK(valid());
        for (float invalid : { -1.f, 1200.1f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
        {
            update.Health = invalid;
            RUNNER_CHECK(!valid());
        }
        update.Health = 0;
        RUNNER_CHECK(valid() && update.Down());
        for (unsigned flags = 1; flags <= 255; ++flags)
        {
            update.Flags = static_cast<std::uint8_t>(flags);
            RUNNER_CHECK(!valid());
            update.Health = 1200;
            RUNNER_CHECK(valid() == !(flags & ~Feedback::Known));
            RUNNER_CHECK(update.WaitingUnit() == (flags & Feedback::AtGate ? 2 : 0));
            update.Health = 0;
        }
        update.Health = 1200;
        update.Flags = Feedback::Checkpoint | Feedback::AtGate;
        RUNNER_CHECK(valid() && !update.Down() && update.WaitingUnit() == 2);
        update.Unit = 255;
        RUNNER_CHECK(!valid());
        update.Unit = 1;
        update.Flags = Feedback::Checkpoint;
        RUNNER_CHECK(valid() && !update.WaitingUnit());
        for (unsigned i = 0; i < sizeof(update); ++i)
            RUNNER_CHECK(!Validate(Kind::Correction, Bytes(buffer).first(i)));
        update.Yaw = 181.f;
        RUNNER_CHECK(!valid());
        update.Yaw = 0;
        update.Feet[2] = std::numeric_limits<float>::quiet_NaN();
        RUNNER_CHECK(!valid());
        RUNNER_CHECK(!Validate(Kind::Correction, Bytes(buffer).first(28)));
        RUNNER_CHECK(PathFor(Kind::Correction) == foundry::network::Transport::UDP);
        RUNNER_CHECK(PathFor(Kind::Controls) == foundry::network::Transport::UDP);
        RUNNER_CHECK(PathFor(Kind::Name) == foundry::network::Transport::TCP);
    }

    /// Only a server limit changes the cap. The original stick, ramp and stance still apply.
    void ServerLimit()
    {
        using campaign::Locomotion;
        Controls pad;
        pad.Forward = 1.f;
        Locomotion motion;
        RUNNER_CHECK(std::abs(motion.Advance(pad, 1.f, 6.f).Speed - .8f) < .00001f);
        RUNNER_CHECK(motion.Advance(pad, 10.f, 6.f).Speed == 6.f);
        RUNNER_CHECK(motion.Advance(pad, 1.f).Speed == 4.5f);
        RUNNER_CHECK(motion.Advance(pad, 10.f, 999.f).Speed == 6.f);
        RUNNER_CHECK(motion.Advance(pad, 1.f, -2.f).Speed == 4.5f);
        RUNNER_CHECK(motion.Advance(pad, 1.f, std::numeric_limits<float>::quiet_NaN()).Speed == 4.5f);
        pad.Buttons = Controls::Crouch;
        RUNNER_CHECK(motion.Advance(pad, 10.f, 6.f).Speed == 2.f);
        RUNNER_CHECK(motion.Advance(pad, 10.f, 1.f).Speed == 1.f);
        pad.Buttons = Controls::Menu;
        RUNNER_CHECK(!motion.Advance(pad, 1.f, 6.f).Speed);
    }

    const Suite Limits(BRUNNER_TEST_NAME, "server-limit", ServerLimit);   ///< Server movement proposals.
    const Suite Motion(BRUNNER_TEST_NAME, "axes", Stick);                 ///< Movement and stance limits.
    const Suite Stance(BRUNNER_TEST_NAME, "stance", Transition);          ///< Crouch, acceleration and release.
    const Suite Frames(BRUNNER_TEST_NAME, "inputs", InputFields);         ///< Packet invariants.
    const Suite History(BRUNNER_TEST_NAME, "prediction", Reconcile);      ///< In-flight correction handling.
    const Suite Feedbacks(BRUNNER_TEST_NAME, "feedback", FeedbackFields); ///< Server-only results.
}
