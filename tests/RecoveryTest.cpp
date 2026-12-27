#include <multiplayer/campaign/Recovery.hpp>

#include <runner/tests/Suite.hpp>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;

    /// A replacement helper, missing input and a stale connection all restart a hold.
    void Timing()
    {
        Rescue rescue;
        for (std::uint64_t t = 0; t < 2500; t += 100)
            RUNNER_CHECK(!rescue.Step(3, t));
        RUNNER_CHECK(!rescue.Step(4, 2500));
        RUNNER_CHECK(!rescue.Step(4, 2500 + Rescue::Freshness + 1));
        RUNNER_CHECK(rescue.Progress() == 0.f);
        RUNNER_CHECK(!rescue.Step(0, 3000));
        for (std::uint64_t t = 3100; t < 5600; t += 100)
            RUNNER_CHECK(!rescue.Step(4, t));
        RUNNER_CHECK(rescue.Step(4, 5600) && rescue.Progress() == 1.f);
    }

    const Suite Holds(BRUNNER_TEST_NAME, "timing", Timing); ///< Hold duration and resets.
}
