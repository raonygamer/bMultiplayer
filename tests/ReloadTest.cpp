#include <multiplayer/campaign/Reload.hpp>

#include <runner/tests/Suite.hpp>

namespace
{
    using namespace multiplayer::campaign;
    using runner::tests::Suite;

    /// @return Half-loaded test weapon with five rounds in reserve.
    Stock Issue()
    {
        Stock stock;
        RUNNER_CHECK(stock.Credit({ ItemKind::Weapon, 1, 2 }));
        RUNNER_CHECK(stock.Credit({ ItemKind::Ammo, 3, 5 }));
        return stock;
    }

    /// A paused reload, a duplicate press and a completed reload cannot move ammunition twice.
    void Magazine()
    {
        auto stock = Issue();
        WeaponClips clips;
        clips.Reload.Frames = 155.f;
        clips.Reload.ReloadFrame = 77.f;
        Reload reload;
        RUNNER_CHECK(reload.Begin(1, 3, 6, clips, 1000));
        RUNNER_CHECK(!reload.Begin(1, 3, 6, clips, 2000));
        RUNNER_CHECK(!reload.Step(stock, 2283));
        RUNNER_CHECK(!reload.Step(stock, 2283));
        RUNNER_CHECK(reload.Step(stock, 2284) == 4);
        RUNNER_CHECK(!reload.Step(stock, 2284));
        RUNNER_CHECK(stock.Loaded(1) == 6 && stock.Reserve(3) == 1);
        RUNNER_CHECK(reload.Uses(1));
        RUNNER_CHECK(!reload.Step(stock, 3584));
        RUNNER_CHECK(!reload.Active());
    }

    /// Several shell insertions can elapse on a slow frame. Interrupted loading still has a closing action.
    void Shells()
    {
        auto stock = Issue();
        WeaponClips clips;
        clips.Shells = { 42.f, 24.f, 12.f, 96.f };
        Reload reload;
        RUNNER_CHECK(reload.Begin(1, 3, 6, clips, 0));
        RUNNER_CHECK(!reload.Step(stock, 899));
        RUNNER_CHECK(reload.Step(stock, 1301) == 2);
        reload.Interrupt();
        RUNNER_CHECK(reload.Step(stock, 1800) == 1);
        RUNNER_CHECK(!reload.Step(stock, 3499) && reload.Active());
        RUNNER_CHECK(!reload.Step(stock, 3501) && !reload.Active());
        RUNNER_CHECK(stock.Loaded(1) == 5 && stock.Reserve(3) == 2);
        RUNNER_CHECK(reload.Begin(1, 3, 6, clips, 5000));
        RUNNER_CHECK(reload.Step(stock, 10000) == 1 && !reload.Active());
        RUNNER_CHECK(stock.Loaded(1) == 6 && stock.Reserve(3) == 1);
    }

    /// A launcher can insert the next round in its firing take. Losing the weapon cancels that transfer.
    void Launcher()
    {
        auto stock = Issue();
        WeaponClips clips;
        clips.Shots[0].Frames = 218.f;
        clips.Shots[0].ReloadFrame = 121.f;
        Reload reload;
        RUNNER_CHECK(!reload.Begin(1, 3, 3, clips, 100));
        RUNNER_CHECK(reload.Begin(1, 3, 3, clips, 100, 4.f));
        RUNNER_CHECK(reload.Step(stock, 2117) == 1);
        RUNNER_CHECK(reload.Active());
        RUNNER_CHECK(!reload.Step(stock, 4000) && !reload.Active());
        RUNNER_CHECK(stock.Fire(1));
        RUNNER_CHECK(reload.Begin(1, 3, 3, clips, 4010, 4.f));
        RUNNER_CHECK(stock.Spend({ ItemKind::Weapon, 1, 2 }));
        RUNNER_CHECK(!reload.Step(stock, 7010) && !reload.Active());
        RUNNER_CHECK(stock.Reserve(3) == 4);
    }

    /// Faster firing shortens the embedded reload, including its transfer, but never a separate reload.
    void Cadence()
    {
        for (const auto [frames, marker, interval] : { std::array{ 218.f, 121.f, 3.599f }, std::array{ 206.f, 93.f, 3.399f } })
        {
            auto stock = Issue();
            WeaponClips clips;
            clips.Shots[0].Frames = frames;
            clips.Shots[0].ReloadFrame = marker;
            const float period = interval / 1.33f;
            const auto insert = static_cast<unsigned>(period * 1000. * marker / frames);
            const auto next = static_cast<unsigned>(period * 1000.);
            Reload reload;
            RUNNER_CHECK(reload.Begin(1, 3, 3, clips, 0, period));
            RUNNER_CHECK(!reload.Step(stock, insert));
            RUNNER_CHECK(reload.Step(stock, insert + 1) == 1 && stock.Reserve(3) == 4);
            RUNNER_CHECK(!reload.Step(stock, next) && reload.Active());
            RUNNER_CHECK(!reload.Step(stock, next + 1) && !reload.Active());
            RUNNER_CHECK(stock.Fire(1));
            RUNNER_CHECK(reload.Begin(1, 3, 3, clips, next + 1, period));
            RUNNER_CHECK(reload.Step(stock, 2 * next + 3) == 1 && !reload.Active());
            RUNNER_CHECK(stock.Fire(1));
            clips.Reload.Frames = 151.f;
            clips.Reload.ReloadFrame = 75.f;
            RUNNER_CHECK(reload.Begin(1, 3, 3, clips, 8000));
            RUNNER_CHECK(!reload.Step(stock, 9249) && reload.Step(stock, 9250) == 1);
            RUNNER_CHECK(!reload.Step(stock, 10516) && reload.Active());
            RUNNER_CHECK(!reload.Step(stock, 10517) && !reload.Active());
        }
    }

    const Suite Timing(BRUNNER_TEST_NAME, "launcher-cadence", Cadence); ///< Modified shot clock.
    const Suite Clip(BRUNNER_TEST_NAME, "marker", Magazine);            ///< Magazine transfer.
    const Suite Loop(BRUNNER_TEST_NAME, "shells", Shells);              ///< Interruption and stalls.
    const Suite Auto(BRUNNER_TEST_NAME, "launcher", Launcher);          ///< Embedded reload.
}
