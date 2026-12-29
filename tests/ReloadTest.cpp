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
        RUNNER_CHECK(reload.Begin(1, 3, 6, clips, false, 1000));
        RUNNER_CHECK(!reload.Begin(1, 3, 6, clips, false, 2000));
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
        RUNNER_CHECK(reload.Begin(1, 3, 6, clips, false, 0));
        RUNNER_CHECK(!reload.Step(stock, 899));
        RUNNER_CHECK(reload.Step(stock, 1301) == 2);
        reload.Interrupt();
        RUNNER_CHECK(reload.Step(stock, 1800) == 1);
        RUNNER_CHECK(!reload.Step(stock, 3499) && reload.Active());
        RUNNER_CHECK(!reload.Step(stock, 3501) && !reload.Active());
        RUNNER_CHECK(stock.Loaded(1) == 5 && stock.Reserve(3) == 2);
        RUNNER_CHECK(reload.Begin(1, 3, 6, clips, false, 5000));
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
        RUNNER_CHECK(!reload.Begin(1, 3, 3, clips, false, 100));
        RUNNER_CHECK(reload.Begin(1, 3, 3, clips, true, 100));
        RUNNER_CHECK(reload.Step(stock, 2117) == 1);
        RUNNER_CHECK(reload.Active());
        RUNNER_CHECK(!reload.Step(stock, 4000) && !reload.Active());
        RUNNER_CHECK(stock.Fire(1));
        RUNNER_CHECK(reload.Begin(1, 3, 3, clips, true, 4010));
        RUNNER_CHECK(stock.Spend({ ItemKind::Weapon, 1, 2 }));
        RUNNER_CHECK(!reload.Step(stock, 7010) && !reload.Active());
        RUNNER_CHECK(stock.Reserve(3) == 4);
    }

    const Suite Clip(BRUNNER_TEST_NAME, "marker", Magazine);   ///< Magazine transfer.
    const Suite Loop(BRUNNER_TEST_NAME, "shells", Shells);     ///< Interruption and stalls.
    const Suite Auto(BRUNNER_TEST_NAME, "launcher", Launcher); ///< Embedded reload.
}
