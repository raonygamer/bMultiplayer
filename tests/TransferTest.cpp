#include <multiplayer/campaign/PickupShare.hpp>
#include <multiplayer/campaign/Stock.hpp>
#include <multiplayer/campaign/Transfer.hpp>
#include <multiplayer/protocol/ItemInput.hpp>

#include <runner/tests/Suite.hpp>

#include <algorithm>
#include <limits>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;

    constexpr Parcel Rifle{ 123, {}, 26, ItemKind::Weapon, 5, 3, 2, true }; ///< Server-selected drop.

    /// World records originate on the host. No item operation lets a guest publish state.
    void Direction()
    {
        for (unsigned i = 0; i < 256; ++i)
        {
            const auto action = static_cast<Exchange>(i);
            Transfer record{ action, 0, Rifle };
            if (action == Exchange::Grant || action == Exchange::Reject)
                record.Ticket = 5;
            if (action == Exchange::Synced)
                record.Item = {};
            const bool host = action == Exchange::Grant || action == Exchange::Reject || action == Exchange::Place ||
                              action == Exchange::Remove || action == Exchange::Synced || action == Exchange::Move;
            RUNNER_CHECK(record.Allows(0) == host);
            for (std::uint8_t seat = 1; seat <= Unassigned; ++seat)
                RUNNER_CHECK(!record.Allows(seat));
        }
    }

    /// The simulation chooses stack sizes, including empty magazines, from its own balances.
    void Offers()
    {
        Stock stock;
        const Item pistol = { ItemKind::Weapon, 1, 12 };
        const Item rifle = { ItemKind::Weapon, 2, 26 };
        const Item attachment = { ItemKind::Suppressor, 1, 1 };
        const Item ammo = { ItemKind::Ammo, 1, 15 };
        RUNNER_CHECK(stock.Credit(pistol));
        RUNNER_CHECK(!stock.Offer(pistol, 2, 0));
        RUNNER_CHECK(stock.Credit(rifle));
        RUNNER_CHECK(!stock.Offer(rifle, 2, 0));
        RUNNER_CHECK(stock.Offer({ ItemKind::Weapon, 2, 999 }, 1, 0) == rifle);
        RUNNER_CHECK(stock.Credit(attachment));
        RUNNER_CHECK(!stock.Offer(attachment, 1, 2));
        RUNNER_CHECK(stock.Offer(attachment, 1, 0) == attachment);
        RUNNER_CHECK(stock.Credit(ammo));
        RUNNER_CHECK(stock.Offer({ ItemKind::Ammo, 1, 50 }, 1, 0) == ammo);
        RUNNER_CHECK(stock.Credit({ ItemKind::Ammo, 7, 5 }));
        RUNNER_CHECK(stock.Offer({ ItemKind::Ammo, 7, 4 }, 1, 0)->Amount == 1);
        for (int shot = 0; shot < 12; ++shot)
            RUNNER_CHECK(stock.Fire(1));
        RUNNER_CHECK(stock.Offer(pistol, 2, 0)->Amount == 0);
        stock.SetSecondary(2, 4);
        const auto plan = stock.Plan({ ItemKind::Weapon, 3, 5 }, 2, 2, 0);
        RUNNER_CHECK(plan && plan->Replace == rifle && plan->Secondary == 4);
        RUNNER_CHECK(!stock.Plan(rifle, 1, 2, 0));
        RUNNER_CHECK(!stock.Plan(pistol, 1, 3, 0));
        RUNNER_CHECK(!stock.Plan({ ItemKind::Weapon, 3, 5 }, 2, 3, 0)->Replace);
        RUNNER_CHECK(!stock.Plan({ ItemKind::Weapon, 3, 5 }, 3, 2, 0));
    }

    /// A receipt can only name the ticket. Test every verb and every possible extra category or variant.
    void Receipts()
    {
        using namespace protocol;
        for (unsigned verb = 0; verb <= 255; ++verb)
        {
            ItemInput input = { 0, 1, 1, 4, 2, static_cast<ItemAction>(verb) };
            RUNNER_CHECK(input.Valid() == (verb >= 2 && verb <= 4));
            input.Key = 999;
            RUNNER_CHECK(input.Valid() == (verb < 2));
        }
        for (const auto action : { ItemAction::Confirm, ItemAction::Cancel })
        {
            const ItemInput receipt = { 0, 1, 1, 1, 1, action };
            RUNNER_CHECK(receipt.Valid());
            for (unsigned i = 1; i <= 255; ++i)
            {
                auto invalid = receipt;
                invalid.Category = static_cast<std::uint8_t>(i);
                RUNNER_CHECK(!invalid.Valid());
                invalid = receipt;
                invalid.Variant = static_cast<std::uint8_t>(i);
                RUNNER_CHECK(!invalid.Valid());
            }
            for (auto field : { &ItemInput::Ticket, &ItemInput::Placement, &ItemInput::Attempt })
            {
                auto invalid = receipt;
                invalid.*field = 0;
                RUNNER_CHECK(!invalid.Valid());
            }
        }
    }

    /// Server reserves determine the remainder for every reserve capacity, including full and empty.
    void Rounds()
    {
        Stock stock;
        RUNNER_CHECK(stock.Credit({ ItemKind::Ammo, 1, 30 }));
        for (unsigned limit = 0; limit <= 65535; ++limit)
        {
            const auto plan = stock.Plan({ ItemKind::Ammo, 1, 26 }, 0, 2, limit);
            RUNNER_CHECK(plan.has_value() == (limit > 30));
            if (plan)
            {
                RUNNER_CHECK(plan->Gain.Amount + plan->Left == 26);
                RUNNER_CHECK(plan->Gain.Amount == std::min(26u, limit - 30));
                RUNNER_CHECK(!plan->Replace);
            }
        }
    }

    /// The 1.25 m native contact disk is independent of round trip time.
    void Reach()
    {
        RUNNER_CHECK(Transfer::InReach({}, { .75f, -1, 1 }, 1, 1.65f));
        RUNNER_CHECK(!Transfer::InReach({}, { .751f, 0, 1 }, 1, 1.65f));
        RUNNER_CHECK(!Transfer::InReach({}, { 0, -1.001f, 0 }, 1, 1.65f));
        RUNNER_CHECK(!Transfer::InReach({}, { 0, 1.3f, 0 }, 1, 1.2f));
        RUNNER_CHECK(Transfer::InReach({}, { 0, 1.3f, 0 }, 1, 1.65f));
        RUNNER_CHECK(!Transfer::InReach({}, { 0, 0, std::numeric_limits<float>::quiet_NaN() }, 1, 1.65f));
    }

    /// Corrupt coordinates and reserved bits must fail before native allocation.
    void Invalid()
    {
        Transfer record{ Exchange::Grant, 24, Rifle };
        for (float& axis : record.Item.Point)
        {
            for (auto bad : { -100000.f, 100000.f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
            {
                axis = bad;
                RUNNER_CHECK(!Transfer::Decode(record.Encode()));
            }
            axis = 0;
        }
        for (const unsigned offset : { 7, 36, 39, 40, 41 })
        {
            auto wire = record.Encode();
            wire.Data[offset] = 0xFE;
            RUNNER_CHECK(!Transfer::Decode(wire));
        }
    }

    /// A seat change preserves the personal balance. Recycled history belongs to the new member.
    void Shares()
    {
        Parcel parcel = { 5, { 1.f, 3.f, 1.f }, 35, ItemKind::Ammo, 0, 2, Unassigned, true };
        PickupShare supply(parcel);
        RUNNER_CHECK(!supply.Portion({}) && !supply.Portion({ 4, Member::Limit + 1 }));
        RUNNER_CHECK(supply.Consume(PickupShare::Host, 0));
        for (unsigned i = 0; i < Member::Limit; ++i)
        {
            const Member current = { i + 1, i };
            RUNNER_CHECK(supply.Portion(current)->Amount == 35);
            RUNNER_CHECK(!supply.Consume(current, 35));
            RUNNER_CHECK(supply.Consume(current, 14));
            RUNNER_CHECK(supply.Portion(current)->Amount == 14);
            RUNNER_CHECK(!supply.Consume(current, 20));
            RUNNER_CHECK(supply.Consume(current, 0));
            RUNNER_CHECK(!supply.Portion(current) && !supply.Consume(current, 0));
            RUNNER_CHECK(supply.Portion({ i + 100, i })->Amount == 35);
        }
        RUNNER_CHECK(!supply.Portion(PickupShare::Host));
        parcel.Point[1] += 2;
        parcel.Amount = 1;
        supply.Move(parcel);
        RUNNER_CHECK(supply.Source().Point == parcel.Point && supply.Source().Amount == 35);
        PickupShare weapon(Rifle);
        RUNNER_CHECK(!weapon.Consume({ 1, 0 }, 1));
        RUNNER_CHECK(weapon.Consume({ 1, 0 }, 0));
        RUNNER_CHECK(weapon.Portion(PickupShare::Host)->Amount == Rifle.Amount);
    }

    /// A pickup can leave BLACK's pool and return with the same server identity.
    /// A slow peer must receive its final pose after the new placement.
    void RestoredMotion()
    {
        const Transfer place{ Exchange::Place, 0, Rifle };
        const Transfer removed{ Exchange::Remove, 0, Rifle };
        const Transfer first{ Exchange::Move, 0, Rifle };
        auto final = first;
        final.Item.Point[0] = 8.f;
        std::deque<Transfer> pending{ place, first, removed, place };
        RUNNER_CHECK(!final.Coalesce(pending));
        RUNNER_CHECK(pending[1].Item.Point[0] == 0.f);
        pending.push_back(final);
        auto other = removed;
        ++other.Item.Key;
        pending.push_back(other);
        final.Item.Point[0] = 9.f;
        RUNNER_CHECK(final.Coalesce(pending));
        RUNNER_CHECK(pending.size() == 6 && pending[4].Item.Point[0] == 9.f && pending[1].Item.Point[0] == 0.f);
        RUNNER_CHECK(!removed.Coalesce(pending) && !place.Coalesce(pending));
        pending.push_back(removed);
        RUNNER_CHECK(!final.Coalesce(pending));
        pending = { first, { Exchange::Synced, 0, {} } };
        RUNNER_CHECK(!final.Coalesce(pending));
    }

    const Suite Restored(BRUNNER_TEST_NAME, "restored-motion", RestoredMotion); ///< Poses across pool reuse.
    const Suite Personal(BRUNNER_TEST_NAME, "personal", Shares);                ///< Per-member collection.
    const Suite Contacts(BRUNNER_TEST_NAME, "reach", Reach);                    ///< Contact boundaries.
    const Suite Routes(BRUNNER_TEST_NAME, "routes", Direction);                 ///< Operation authority.
    const Suite Identity(BRUNNER_TEST_NAME, "deposits", Offers);                ///< Voluntary drops.
    const Suite Grants(BRUNNER_TEST_NAME, "commits", Receipts);                 ///< Matching grants.
    const Suite Boxes(BRUNNER_TEST_NAME, "remainders", Rounds);                 ///< Partial ammunition collection.
    const Suite Malformed(BRUNNER_TEST_NAME, "wire", Invalid);                  ///< Corrupt item entries.
}
