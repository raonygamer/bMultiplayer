#include <multiplayer/campaign/Recovery.hpp>

#include <runner/tests/Suite.hpp>

#include <algorithm>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;

    /// Neither occupant can inherit an earlier recovery after an assigned slot is recycled.
    void Occupants()
    {
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            for (const auto checkpoint : { false, true })
            {
                auto grant = Recovery::Grant(0xFFFFFFFF, slot, 0xFF800000, checkpoint);
                grant.Address(4, 0);
                RUNNER_CHECK(grant.Authorized(0, 4));
                RUNNER_CHECK(grant.Targets(0) && !grant.Targets(1));
                RUNNER_CHECK(Recovery::Matches(grant, 0xFFFFFFFF, 0xFF800000));
                RUNNER_CHECK(!Recovery::Matches(grant, 0, 0xFF800000));
                RUNNER_CHECK(!Recovery::Matches(grant, 2, 0xFF800000));
                RUNNER_CHECK(!Recovery::Matches(grant, 0xFFFFFFFF, 15));
                RUNNER_CHECK(!Recovery::Matches(grant, 0xFFFFFFFF, 0));
                grant.Data[8] = 1;
                RUNNER_CHECK(!grant.Authorized(1, 0));
                RUNNER_CHECK(!grant.Authorized(0, 4));
                RUNNER_CHECK(!Recovery::Matches(grant, 0xFFFFFFFF, 0xFF800000));
            }
        }
    }

    /// The wire validator must treat participant numbers as integers even for NaN bit patterns.
    void Encoding()
    {
        auto grant = Recovery::Grant(0x7F800000, 5, 0x7FC00000, true);
        grant.Address(2, 255);
        std::array<std::uint8_t, Event::Short + 4> record = {};
        std::copy_n(grant.Data.begin(), Event::Short, record.begin() + 4);
        for (unsigned i = 0; i < record.size(); ++i)
            RUNNER_CHECK(!protocol::RecordSize(protocol::Kind::World, Bytes(record).first(i)));
        RUNNER_CHECK(protocol::RecordSize(protocol::Kind::World, record) == record.size());
        for (unsigned i = 0; i <= 255; ++i)
        {
            auto bad = record;
            bad[11] = static_cast<std::uint8_t>(i);
            RUNNER_CHECK(bool(protocol::RecordSize(protocol::Kind::World, bad)) == (i < Capacity));
            bad = record;
            bad[12] = static_cast<std::uint8_t>(i);
            RUNNER_CHECK(bool(protocol::RecordSize(protocol::Kind::World, bad)) == (i == 0));
            bad = record;
            bad[22] = static_cast<std::uint8_t>(i);
            RUNNER_CHECK(bool(protocol::RecordSize(protocol::Kind::World, bad)) == (i <= 1));
        }
    }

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

    const Suite Participants(BRUNNER_TEST_NAME, "occupants", Occupants); ///< Recovery identity.
    const Suite Messages(BRUNNER_TEST_NAME, "wire", Encoding);           ///< Wire bounds.
    const Suite Holds(BRUNNER_TEST_NAME, "timing", Timing);              ///< Hold duration and resets.
}
