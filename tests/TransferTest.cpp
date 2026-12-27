#include <multiplayer/campaign/Transfer.hpp>

#include <runner/tests/Suite.hpp>

#include <limits>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;

    constexpr Parcel Rifle{ 123, {}, 26, ItemKind::Weapon, 5, 3, 2, true }; ///< Server-selected drop.

    /// All world operations are directional, including the two opposite baseline markers.
    void Direction()
    {
        for (unsigned i = 0; i < 256; ++i)
        {
            const auto action = static_cast<Exchange>(i);
            Transfer record{ action, 0, Rifle };
            if (action == Exchange::Offer || action == Exchange::Swap)
                record.Item.Key = 0;
            const bool host = i == 4 || i == 5 || i == 8 || i == 9 || i == 11 || i == 12;
            const bool guest = i == 1 || i == 2 || i == 3 || i == 6 || i == 7 || i == 10;
            RUNNER_CHECK(record.Allows(0) == host);
            RUNNER_CHECK(record.Allows(2) == guest);
            RUNNER_CHECK(!record.Allows(Capacity));
            RUNNER_CHECK(!record.Allows(Unassigned));
        }
    }

    /// Deposits cannot impersonate another holder or allocate their own world ID.
    void Offers()
    {
        for (const auto action : { Exchange::Offer, Exchange::Swap })
        {
            Transfer record{ action, 34, Rifle };
            RUNNER_CHECK(!record.Allows(2));
            record.Item.Key = 0;
            for (unsigned i = 0; i < Capacity; ++i)
                RUNNER_CHECK(record.Allows(i) == (i == 2));
            record.Item.Unit = 0;
            RUNNER_CHECK(!record.Allows(2));
            record.Item.Unit = 3;
            record.Item.Dropped = false;
            RUNNER_CHECK(!record.Allows(2));
            record.Item.Dropped = true;
            record.Item.Kind = ItemKind::Kit;
            RUNNER_CHECK(record.Allows(2) == (action == Exchange::Offer));
        }
    }

    /// A valid ticket cannot substitute another item, amount, operation or owner.
    void Receipts()
    {
        for (const auto action : { Exchange::Claim, Exchange::Offer })
        {
            const Transfer held{ action, 0xFFFFFFFF, Rifle };
            const Transfer receipt{ Exchange::Commit, held.Ticket, Rifle };
            RUNNER_CHECK(held.Accepts(receipt));
            RUNNER_CHECK(held.Accepts(Transfer::Decode(receipt.Encode()).value()));
            for (const unsigned offset : { 7, 10, 17, 30, 33, 34, 35, 36, 37, 38, 39, 40 })
            {
                auto wire = receipt.Encode();
                wire.Data[offset] ^= 1;
                const auto changed = Transfer::Decode(wire);
                RUNNER_CHECK(!changed || !held.Accepts(*changed));
            }
            auto stale = receipt;
            stale.Ticket = 0;
            RUNNER_CHECK(!held.Accepts(stale));
            RUNNER_CHECK(!receipt.Accepts(receipt));
        }
    }

    /// Only a dropped box can have a remainder. Every accepted partial claim makes progress.
    void Rounds()
    {
        Transfer held{ Exchange::Claim, 4, Rifle };
        held.Item.Kind = ItemKind::Ammo;
        Transfer receipt{ Exchange::Commit, 4, held.Item };
        for (unsigned rounds = 0; rounds <= 65535; ++rounds)
        {
            receipt.Item.Amount = static_cast<std::uint16_t>(rounds);
            RUNNER_CHECK(held.Accepts(receipt) == (rounds < Rifle.Amount));
        }
        held.Item.Dropped = receipt.Item.Dropped = false;
        receipt.Item.Amount = 1;
        RUNNER_CHECK(!held.Accepts(receipt));
        held.Action = Exchange::Offer;
        held.Item.Dropped = receipt.Item.Dropped = true;
        RUNNER_CHECK(!held.Accepts(receipt));
        receipt.Item.Amount = Rifle.Amount;
        RUNNER_CHECK(held.Accepts(receipt));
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

    const Suite Routes(BRUNNER_TEST_NAME, "routes", Direction);  ///< Operation authority.
    const Suite Identity(BRUNNER_TEST_NAME, "deposits", Offers); ///< Voluntary drops.
    const Suite Grants(BRUNNER_TEST_NAME, "commits", Receipts);  ///< Matching grants.
    const Suite Boxes(BRUNNER_TEST_NAME, "remainders", Rounds);  ///< Partial ammunition collection.
    const Suite Malformed(BRUNNER_TEST_NAME, "wire", Invalid);   ///< Corrupt item entries.
}
