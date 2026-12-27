#include <multiplayer/campaign/Stock.hpp>

#include <runner/tests/Suite.hpp>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;
    constexpr ServerRules Rules{ RuleMode::Off };    ///< All categories exclusive.
    constexpr Item Rifle{ ItemKind::Weapon, 5, 30 }; ///< Loaded from the shared rifle pool.
    constexpr Item Round{ ItemKind::Ammo, 3, 1 };    ///< A single rifle shot.
    constexpr Item Kit{ ItemKind::Kit, 0, 1 };       ///< Pouch entry.

    /// An empty magazine is still one weapon. A second copy requires another pickup.
    void Ownership()
    {
        Stock held;
        for (std::uint8_t id = 0; id < Inventory::WeaponCount; ++id)
        {
            const Item gun{ ItemKind::Weapon, id, 0 };
            RUNNER_CHECK(!held.Has(gun, 3, Rules));
            held.Credit(gun, 3);
            held.Credit(gun, 3);
            RUNNER_CHECK(held.Spend(gun, 3, Rules));
            RUNNER_CHECK(!held.Spend(gun, 3, Rules));
        }
    }

    /// Reloading cannot mint rounds. A failed full-magazine debit cannot consume a gun.
    void Magazine()
    {
        Stock held;
        held.Credit(Rifle, 3);
        held.Credit(Rifle, 3);
        RUNNER_CHECK(held.Spend(Round, Stock::NoPool, Rules));
        RUNNER_CHECK(!held.Spend(Rifle, 3, Rules));
        auto partial = Rifle;
        --partial.Amount;
        RUNNER_CHECK(held.Spend(partial, 3, Rules));
        RUNNER_CHECK(!held.Spend(Round, Stock::NoPool, Rules));
        held.Credit({ ItemKind::Ammo, 3, 20 });
        RUNNER_CHECK(!held.Spend(partial, 3, Rules));
        for (unsigned i = 0; i < 20; ++i)
            RUNNER_CHECK(held.Spend(Round, Stock::NoPool, Rules));
        RUNNER_CHECK(!held.Spend(Round, Stock::NoPool, Rules));
    }

    /// A server can enable infinite ammunition without authorizing all possible drops.
    void Infinite()
    {
        Stock held;
        constexpr ServerRules enabled{ RuleMode::On };
        held.Refill(3, 30);
        held.Refill(3, 12);
        held.Refill(3, 65536);
        held.Refill(Stock::NoPool, 100);
        RUNNER_CHECK(!held.Spend(Rifle, 3, enabled));
        RUNNER_CHECK(!held.Spend({ ItemKind::Ammo, 7, 1 }, Stock::NoPool, enabled));
        RUNNER_CHECK(held.Spend({ ItemKind::Ammo, 3, 30 }, Stock::NoPool, enabled));
        RUNNER_CHECK(!held.Spend(Round, Stock::NoPool, enabled));
    }

    /// A secondary reserve cannot be paid by rifle or 40 mm rounds, nor survive dropping the weapon.
    void Secondary()
    {
        Stock held;
        const Item weapon{ ItemKind::Weapon, 16, 30 };
        held.SetSecondary(16, 2);
        held.Credit(weapon, 3);
        held.Credit({ ItemKind::Ammo, 5, 4 });
        RUNNER_CHECK(!held.FireSecondary(16));
        held.SetSecondary(16, 3);
        RUNNER_CHECK(!held.FireSecondary(17));
        RUNNER_CHECK(!held.FireSecondary(7));
        for (unsigned i = 0; i < 3; ++i)
            RUNNER_CHECK(held.FireSecondary(16));
        RUNNER_CHECK(!held.FireSecondary(16));
        RUNNER_CHECK(held.Spend({ ItemKind::Ammo, 5, 4 }, Stock::NoPool, Rules));
        held.SetSecondary(16, 1);
        RUNNER_CHECK(held.Spend(weapon, 3, Rules));
        held.Credit(weapon, 3);
        RUNNER_CHECK(!held.FireSecondary(16));
    }

    /// Every attachment belongs to exactly one weapon and may change hands only once.
    void Attachments()
    {
        Stock held;
        for (std::uint8_t id = 0; id < Inventory::WeaponCount; ++id)
        {
            const Item item{ ItemKind::Suppressor, id, 1 };
            held.Credit(item);
            for (unsigned other = 0; other < 256; ++other)
            {
                auto candidate = item;
                candidate.ID = static_cast<std::uint8_t>(other);
                RUNNER_CHECK(held.Has(candidate, Stock::NoPool, Rules) == (other == id));
            }
            RUNNER_CHECK(held.Spend(item, Stock::NoPool, Rules));
            RUNNER_CHECK(!held.Spend(item, Stock::NoPool, Rules));
        }
    }

    /// Toggling one category must not affect unrelated items or erase legitimate local pickups.
    void Policy()
    {
        Stock held;
        held.Credit(Kit);
        RUNNER_CHECK(held.Spend(Kit, Stock::NoPool, Rules));
        RUNNER_CHECK(!held.Spend(Kit, Stock::NoPool, Rules));
        auto local = Rules;
        local.Exclusive &= ~ServerRules::Health;
        held.Observe(local);
        held.Observe(Rules);
        RUNNER_CHECK(held.Has(Kit, Stock::NoPool, Rules));
        RUNNER_CHECK(!held.Has(Rifle, 3, Rules));
        RUNNER_CHECK(!held.Has(Round, Stock::NoPool, Rules));
        held = {};
        RUNNER_CHECK(!held.Has(Kit, Stock::NoPool, Rules));
    }

    /// Out-of-catalog IDs are invalid even for local pickups.
    void Bounds()
    {
        Stock held;
        constexpr ServerRules local{ RuleMode::On, 0 };
        for (unsigned kind = 0; kind < 256; ++kind)
        {
            const Item unknown{ static_cast<ItemKind>(kind), 255, 1 };
            held.Credit(unknown);
            RUNNER_CHECK(!held.Spend(unknown, Stock::NoPool, local));
        }
        RUNNER_CHECK(!held.Spend({ ItemKind::Kit, 0, 2 }, Stock::NoPool, local));
        RUNNER_CHECK(!held.Spend({ ItemKind::Ammo, 0, 0 }, Stock::NoPool, local));
    }

    const Suite Alternate(BRUNNER_TEST_NAME, "secondary", Secondary); ///< Independent launcher reserve.
    const Suite Guns(BRUNNER_TEST_NAME, "ownership", Ownership);      ///< No duplicate drops.
    const Suite Ammo(BRUNNER_TEST_NAME, "magazines", Magazine);       ///< Atomic magazine debit.
    const Suite Refill(BRUNNER_TEST_NAME, "infinite", Infinite);      ///< Refill policy.
    const Suite Gear(BRUNNER_TEST_NAME, "attachments", Attachments);  ///< Compatible suppressors.
    const Suite Changes(BRUNNER_TEST_NAME, "rules", Policy);          ///< Partial host overrides.
    const Suite Unknown(BRUNNER_TEST_NAME, "bounds", Bounds);         ///< Invalid requests.
}
