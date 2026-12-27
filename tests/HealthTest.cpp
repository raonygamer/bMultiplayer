#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Health.hpp>
#include <multiplayer/campaign/Projectiles.hpp>

#include <runner/tests/Suite.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using runner::tests::Suite;

    /// Crossing units or reloading on the guest cannot replenish a server record.
    void Lifetime()
    {
        Health points;
        RUNNER_CHECK(!points.Hurt(1) && !points.Treat(false));
        for (unsigned difficulty = 0; difficulty < 4; ++difficulty)
        {
            const float full = difficulty < 2 ? 1200 : 750;
            points.Observe(1, difficulty, false);
            RUNNER_CHECK(points.Remaining() == full);
            RUNNER_CHECK(points.Hurt(1));
            points.Observe(1, difficulty, false);
            RUNNER_CHECK(points.Remaining() == full - 1);
            points.Observe(2, difficulty, false);
            RUNNER_CHECK(points.Remaining() == full);
            points.Observe(0, difficulty, false);
            RUNNER_CHECK(points.Remaining() == 0);
        }
    }

    /// A lethal pellet wins once even with a second strike or health pack on the same tick.
    void Knockdown()
    {
        Health points;
        points.Observe(7, 2, false);
        for (unsigned i = 0; i < 28; ++i)
            RUNNER_CHECK(points.Hurt(26));
        RUNNER_CHECK(points.Remaining() == 22);
        RUNNER_CHECK(points.Hurt(26));
        RUNNER_CHECK(!points.Hurt(26) && !points.Treat(true));
        points.Observe(7, 2, true);
        points.Observe(7, 2, true);
        RUNNER_CHECK(points.Remaining() == 0 && !points.Treat(false));
        points.Observe(7, 2, false);
        RUNNER_CHECK(points.Remaining() == 750);
        points.Observe(7, 2, true);
        points.Observe(8, 2, false);
        RUNNER_CHECK(points.Remaining() == 750);
    }

    /// Both native kit formulae at every integral starting health.
    void Pouch()
    {
        for (bool small : { false, true })
            for (unsigned difficulty : { 0u, 3u })
            {
                const int full = difficulty == 0 ? 1200 : 750;
                for (int remaining = 0; remaining <= full; ++remaining)
                {
                    Health points;
                    points.Observe(5, difficulty, false);
                    points.Hurt(static_cast<float>(full - remaining));
                    const bool possible = remaining && remaining != full;
                    RUNNER_CHECK(points.Treat(small) == possible);
                    const auto target = std::sqrt(double(remaining) / full + (small ? .25 : .5)) * full;
                    const auto expected = possible ? std::min(double(full), target) : remaining;
                    RUNNER_CHECK(std::abs(points.Remaining() - expected) < .001);
                }
            }
    }

    /// A bad hit must leave the next genuine wound payable.
    void Inputs()
    {
        Health points;
        points.Observe(7, 1, false);
        for (float bad : { 0.f, -1.f, -0.f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
            RUNNER_CHECK(!points.Hurt(bad));
        RUNNER_CHECK(points.Remaining() == 1200);
        RUNNER_CHECK(points.Hurt(std::numeric_limits<float>::max()) && points.Remaining() == 0);
    }

    /// Verify all sender routes and every truncation before the envelope is consumed.
    void Wire()
    {
        Event hit(Operation::Wound);
        hit.Address(3, 192);
        protocol::Write(hit.Data, 10, 0xFFFFFFFFu);
        protocol::Write(hit.Data, 14, 1150.f);
        protocol::Write(hit.Data, 18, 50.f);
        std::array<std::uint8_t, Event::Short + 4> frame = {};
        std::copy_n(hit.Data.begin(), Event::Short, frame.begin() + 4);
        for (unsigned n = 0; n < frame.size(); ++n)
            RUNNER_CHECK(!protocol::RecordSize(protocol::Kind::World, Bytes(frame).first(n)));
        for (unsigned i = 0; i <= 255; ++i)
        {
            frame[12] = static_cast<std::uint8_t>(i);
            RUNNER_CHECK(bool(protocol::RecordSize(protocol::Kind::World, frame)) == (i == 0));
        }
        frame[12] = 0;
        for (const auto offset : { 18u, 22u })
        {
            for (float bad : { -1.f, 1200.1f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
            {
                auto copy = frame;
                protocol::Write(copy, offset, bad);
                RUNNER_CHECK(!protocol::RecordSize(protocol::Kind::World, copy));
            }
        }
        frame[8] = static_cast<std::uint8_t>(Operation::Treat);
        for (unsigned i = 0; i <= 255; ++i)
        {
            frame[12] = static_cast<std::uint8_t>(i);
            RUNNER_CHECK(bool(protocol::RecordSize(protocol::Kind::World, frame)) == (i && i < Capacity));
        }
    }

    /// Only a current thrower can damage another player. Preserve self damage without team damage.
    void Explosions()
    {
        using campaign::Projectiles;
        for (std::uint8_t victim = 0; victim <= Capacity; ++victim)
        {
            const bool active = victim && victim < Capacity;
            for (unsigned id = 0; id <= 255; ++id)
            {
                const auto owner = static_cast<std::uint8_t>(id);
                const bool occupied = active && owner && owner < Capacity;
                RUNNER_CHECK(!Projectiles::HitsGuest(victim, 1, owner, false, true));
                RUNNER_CHECK(Projectiles::HitsGuest(victim, 1, owner, true, false) == (occupied && victim == owner));
                RUNNER_CHECK(Projectiles::HitsGuest(victim, 1, owner, true, true) == occupied);
                RUNNER_CHECK(Projectiles::HitsGuest(victim, id, Unassigned, false, false) == (active && (id == 0 || id == 2)));
                RUNNER_CHECK(Projectiles::HitsGuest(victim, id, Unassigned, false, true) == (active && (id == 0 || id == 2 || id == 3)));
            }
        }
    }

    const Suite Blasts(BRUNNER_TEST_NAME, "blast-ownership", Explosions); ///< Every side and guest identity.
    const Suite Seats(BRUNNER_TEST_NAME, "occupants", Lifetime);          ///< Seat reuse.
    const Suite Falls(BRUNNER_TEST_NAME, "lethal", Knockdown);            ///< Lethal edge.
    const Suite Kits(BRUNNER_TEST_NAME, "kit-amounts", Pouch);            ///< Exact healing.
    const Suite Invalid(BRUNNER_TEST_NAME, "invalid-hit", Inputs);        ///< Nonfinite damage.
    const Suite Packets(BRUNNER_TEST_NAME, "wire", Wire);                 ///< Packet framing.
}
