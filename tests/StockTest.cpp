#include <multiplayer/campaign/Stock.hpp>
#include <multiplayer/campaign/WeaponOrder.hpp>

#include <runner/tests/Suite.hpp>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;
    constexpr Item Rifle{ ItemKind::Weapon, 5, 30 }; ///< Loaded from the shared rifle pool.
    constexpr Item Round{ ItemKind::Ammo, 3, 1 };    ///< A single rifle shot.
    constexpr Item Kit{ ItemKind::Kit, 0, 1 };       ///< Pouch entry.

    /// The two native names can disagree with the server after a switch, a drop or a second retry.
    void Checkpoint()
    {
        protocol::Equipment state;
        state.Attempt = 1;
        state.Weapons = (1u << 6) | (1u << 14) | (1u << 16);
        for (const std::uint8_t held : { 6, 14, 16 })
        {
            state.Selected = held + 1;
            for (const std::uint8_t next : { 6, 14, 16, 17, 255 })
            {
                const WeaponOrder order(state, { held, next });
                const auto ids = order.Weapons();
                RUNNER_CHECK(ids.size() == 3 && ids.front() == held);
                if (next != held && next < protocol::Equipment::WeaponCount)
                    RUNNER_CHECK(ids[1] == next);
                RUNNER_CHECK(((1u << ids[0]) | (1u << ids[1]) | (1u << ids[2])) == state.Weapons);
            }
        }
        state.Weapons &= ~(1u << 14);
        const WeaponOrder pair(state, { 14, 14 });
        RUNNER_CHECK(pair.Weapons().size() == 2 && pair.Weapons()[0] == 16 && pair.Weapons()[1] == 6);
        state.Weapons = 1;
        state.Selected = 0;
        const WeaponOrder only(state, { 16, 6 });
        RUNNER_CHECK(only.Weapons().size() == 1 && only.Weapons()[0] == 0);
        state.Weapons = 0;
        RUNNER_CHECK(WeaponOrder(state, { 16, 6 }).Weapons().empty());
    }

    /// An empty magazine is still one weapon. A second copy requires another pickup.
    void Ownership()
    {
        Stock held;
        for (std::uint8_t id = 0; id < Inventory::WeaponCount; ++id)
        {
            const Item gun{ ItemKind::Weapon, id, 0 };
            RUNNER_CHECK(!held.Has(gun));
            held.Credit(gun);
            held.Credit(gun);
            RUNNER_CHECK(held.Spend(gun));
            RUNNER_CHECK(!held.Spend(gun));
        }
    }

    /// One magazine can never be spent as reserve or attached to another gun.
    void Magazine()
    {
        Stock held;
        RUNNER_CHECK(held.Credit(Rifle));
        RUNNER_CHECK(!held.Credit(Rifle));
        RUNNER_CHECK(!held.Spend(Round));
        RUNNER_CHECK(held.Fire(Rifle.ID));
        RUNNER_CHECK(!held.Spend(Rifle));
        RUNNER_CHECK(!held.Spend({ ItemKind::Weapon, Rifle.ID, 0 }));
        RUNNER_CHECK(held.Credit({ ItemKind::Ammo, 3, 20 }));
        RUNNER_CHECK(held.Load(Rifle.ID, 3, 30, 30) == 1);
        RUNNER_CHECK(held.Load(Rifle.ID, 3, 30, 30) == 0);
        RUNNER_CHECK(held.Spend(Rifle));
        RUNNER_CHECK(held.Loaded(Rifle.ID) == 0);
        RUNNER_CHECK(!held.Fire(Rifle.ID));
        RUNNER_CHECK(held.Reserve(3) == 19);
    }

    /// No number of trigger requests can consume loose ammunition without a reload.
    void Empty()
    {
        Stock held;
        RUNNER_CHECK(held.Credit(Rifle));
        RUNNER_CHECK(held.Credit({ ItemKind::Ammo, 3, 22 }));
        for (unsigned i = 0; i < 30; ++i)
            RUNNER_CHECK(held.Fire(Rifle.ID));
        RUNNER_CHECK(!held.Fire(Rifle.ID));
        RUNNER_CHECK(held.Load(Rifle.ID, 3, 30, 0) == 0);
        RUNNER_CHECK(held.Load(Rifle.ID, 3, 30, 1) == 1);
        RUNNER_CHECK(held.Load(Rifle.ID, 3, 30, 30) == 21);
        RUNNER_CHECK(!held.Reserve(3));
        RUNNER_CHECK(held.Loaded(Rifle.ID) == 22);
    }

    /// Repeated awards and malformed stack widths cannot wrap into an empty balance.
    void Limits()
    {
        Stock held;
        RUNNER_CHECK(held.Credit({ ItemKind::Ammo, 3, 65535 }));
        RUNNER_CHECK(!held.Credit(Round));
        RUNNER_CHECK(held.Reserve(3) == 65535);
        RUNNER_CHECK(!held.Reserve(100));
        RUNNER_CHECK(held.Credit({ ItemKind::Kit, 0, 3 }));
        RUNNER_CHECK(!held.Credit(Kit));
        RUNNER_CHECK(held.Packs() == 3);
        RUNNER_CHECK(held.Credit(Rifle));
        RUNNER_CHECK(held.Load(Rifle.ID, 3, 65536, 65535) == 0);
        RUNNER_CHECK(held.Load(255, 3, 50, 50) == 0);
        RUNNER_CHECK(held.Load(Rifle.ID, 255, 50, 50) == 0);
        RUNNER_CHECK(!held.Fire(255));
        RUNNER_CHECK(held.Count() == 1);
        RUNNER_CHECK(held.Loaded(Rifle.ID) == 30);
        RUNNER_CHECK(held.Reserve(3) == 65535);
    }

    /// A server can enable infinite ammunition without authorizing all possible drops.
    void Infinite()
    {
        Stock held;
        held.Refill(3, 30);
        held.Refill(3, 12);
        held.Refill(3, 65536);
        held.Refill(Inventory::AmmoCount, 100);
        RUNNER_CHECK(!held.Spend(Rifle));
        RUNNER_CHECK(!held.Spend({ ItemKind::Ammo, 7, 1 }));
        RUNNER_CHECK(held.Spend({ ItemKind::Ammo, 3, 30 }));
        RUNNER_CHECK(!held.Spend(Round));
    }

    /// A secondary reserve cannot be paid by rifle or 40 mm rounds, nor survive dropping the weapon.
    void Secondary()
    {
        Stock held;
        const Item weapon{ ItemKind::Weapon, 16, 30 };
        held.SetSecondary(16, 2);
        held.Credit(weapon);
        held.Credit({ ItemKind::Ammo, 5, 4 });
        RUNNER_CHECK(!held.Fire(16, true));
        held.SetSecondary(16, 3);
        RUNNER_CHECK(!held.Fire(17, true));
        RUNNER_CHECK(!held.Fire(7, true));
        for (unsigned i = 0; i < 3; ++i)
            RUNNER_CHECK(held.Fire(16, true));
        RUNNER_CHECK(!held.Fire(16, true));
        RUNNER_CHECK(held.Spend({ ItemKind::Ammo, 5, 4 }));
        held.SetSecondary(16, 1);
        RUNNER_CHECK(held.Spend(weapon));
        held.Credit(weapon);
        RUNNER_CHECK(!held.Fire(16, true));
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
                RUNNER_CHECK(held.Has(candidate) == (other == id));
            }
            RUNNER_CHECK(held.Spend(item));
            RUNNER_CHECK(!held.Spend(item));
        }
    }

    /// Every mode checks the earned quantity. Sharing only affects how a pickup is consumed.
    void Policy()
    {
        Stock held;
        RUNNER_CHECK(held.Credit(Kit));
        RUNNER_CHECK(held.Spend(Kit));
        RUNNER_CHECK(!held.Spend(Kit));
        RUNNER_CHECK(!held.Has(Kit));
        RUNNER_CHECK(!held.Has(Rifle));
        RUNNER_CHECK(!held.Has(Round));
    }

    /// Out-of-catalog IDs are invalid even for local pickups.
    void Bounds()
    {
        Stock held;
        for (unsigned kind = 0; kind < 256; ++kind)
        {
            const Item unknown{ static_cast<ItemKind>(kind), 255, 1 };
            held.Credit(unknown);
            RUNNER_CHECK(!held.Spend(unknown));
        }
        RUNNER_CHECK(!held.Spend({ ItemKind::Kit, 0, 2 }));
        RUNNER_CHECK(!held.Spend({ ItemKind::Ammo, 0, 0 }));
    }

    /// Focus follows its item through a draw, partial transfer and removal, even on the third slot.
    void Focus()
    {
        Inventory before;
        before.Count = 6;
        before.Items[0].Held = Rifle;
        before.Items[1].Held = { ItemKind::Weapon, 14, 7 };
        before.Items[2].Held = { ItemKind::Weapon, 10, 100 };
        before.Items[3].Held = Round;
        before.Items[4].Held = { ItemKind::Suppressor, 5, 1 };
        before.Items[5].Held = { ItemKind::Suppressor, 14, 1 };
        Inventory after = before;
        std::swap(after.Items[0], after.Items[2]);
        after.Items[2].Held.Amount = 0;
        RUNNER_CHECK(after.Follow(before, 0) == 2);
        RUNNER_CHECK(after.Follow(before, 2) == 0);
        RUNNER_CHECK(after.Follow(before, 4) == 4);
        after.Items[3] = after.Items[4];
        after.Items[4] = after.Items[5];
        after.Count = 5;
        RUNNER_CHECK(after.Follow(before, 3) == 3 && after.Follow(before, 5) == 4);
        RUNNER_CHECK(!after.Follow(before, before.Count));
        RUNNER_CHECK(!Inventory{}.Follow(after, 2));
    }

    const Suite Selection(BRUNNER_TEST_NAME, "focus", Focus);         ///< Carried item selection.
    const Suite Dry(BRUNNER_TEST_NAME, "empty", Empty);               ///< No firing from reserves.
    const Suite Maximum(BRUNNER_TEST_NAME, "limits", Limits);         ///< No debt or overflow.
    const Suite Alternate(BRUNNER_TEST_NAME, "secondary", Secondary); ///< Independent launcher reserve.
    const Suite Saved(BRUNNER_TEST_NAME, "checkpoint", Checkpoint);   ///< Private equipment and native order.
    const Suite Guns(BRUNNER_TEST_NAME, "ownership", Ownership);      ///< No duplicate drops.
    const Suite Ammo(BRUNNER_TEST_NAME, "magazines", Magazine);       ///< Atomic magazine debit.
    const Suite Refill(BRUNNER_TEST_NAME, "infinite", Infinite);      ///< Refill policy.
    const Suite Gear(BRUNNER_TEST_NAME, "attachments", Attachments);  ///< Compatible suppressors.
    const Suite Changes(BRUNNER_TEST_NAME, "rules", Policy);          ///< Consistent ownership.
    const Suite Unknown(BRUNNER_TEST_NAME, "bounds", Bounds);         ///< Invalid requests.
}
