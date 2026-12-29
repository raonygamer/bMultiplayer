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
        RUNNER_CHECK(!points.Hurt(1) && !points.Injured());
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
        RUNNER_CHECK(!points.Hurt(26) && !points.Injured());
        points.Observe(7, 2, true);
        points.Observe(7, 2, true);
        RUNNER_CHECK(points.Remaining() == 0 && !points.Injured());
        points.Observe(7, 2, false);
        RUNNER_CHECK(points.Remaining() == 750);
        points.Observe(7, 2, true);
        points.Observe(8, 2, false);
        RUNNER_CHECK(points.Remaining() == 750);
    }

    /// A rescue restores a fraction of full HP once. Healing can still reach the original pool.
    void Respawn()
    {
        for (unsigned difficulty = 0; difficulty < 4; ++difficulty)
        {
            const float full = difficulty < 2 ? 1200.f : 750.f;
            Health points;
            for (std::uint8_t percent = 1; percent <= 100; ++percent)
            {
                points.Observe(1, difficulty, false, percent);
                RUNNER_CHECK(points.Remaining() == full);
                RUNNER_CHECK(points.Hurt(full));
                points.Observe(1, difficulty, true, 100);
                points.Observe(1, difficulty, true, percent);
                RUNNER_CHECK(!points.Remaining());
                points.Observe(1, difficulty, false, percent);
                const float restored = full * percent / 100.f;
                RUNNER_CHECK(points.Remaining() == restored && points.Injured() == (percent < 100));
                RUNNER_CHECK(points.Hurt(1.f));
                points.Observe(1, difficulty, false, 100);
                RUNNER_CHECK(points.Remaining() == restored - 1.f);
                RUNNER_CHECK(points.ApplyTreatment(restored - 1.f, full, []
                {
                    return true;
                }));
            }
            points.Observe(1, difficulty, true, 25);
            points.Observe(2, difficulty, false, 25);
            RUNNER_CHECK(points.Remaining() == full);
        }
    }

    /// Only the server's validated treatment result can credit a living account or debit a pouch.
    void Pouch()
    {
        for (unsigned difficulty = 0; difficulty < 4; ++difficulty)
        {
            const int full = difficulty < 2 ? 1200 : 750;
            for (int remaining = 0; remaining <= full; ++remaining)
            {
                Health points;
                points.Observe(5, difficulty, false);
                points.Hurt(static_cast<float>(full - remaining));
                unsigned payments = 0;
                const auto spend = [&]
                {
                    ++payments;
                    return true;
                };
                const float before = static_cast<float>(remaining);
                const float after = static_cast<float>(full);
                const bool possible = remaining && remaining != full;
                RUNNER_CHECK(!points.ApplyTreatment(before, before, spend));
                RUNNER_CHECK(!points.ApplyTreatment(before, before - 1, spend));
                RUNNER_CHECK(!points.ApplyTreatment(before, after + 1, spend));
                RUNNER_CHECK(!points.ApplyTreatment(before, std::numeric_limits<float>::quiet_NaN(), spend));
                RUNNER_CHECK(!points.ApplyTreatment(before, std::numeric_limits<float>::infinity(), spend));
                RUNNER_CHECK(!points.ApplyTreatment(before, after, []
                {
                    return false;
                }));
                RUNNER_CHECK(!payments && points.Remaining() == before);
                RUNNER_CHECK(points.ApplyTreatment(before, after, spend) == possible);
                RUNNER_CHECK(!points.ApplyTreatment(before, after, spend));
                RUNNER_CHECK(payments == unsigned(possible));
                RUNNER_CHECK(points.Remaining() == (possible ? after : before));
            }
        }
    }

    /// Preserve the fractional result measured in BLACK. A later wound invalidates an earlier treatment.
    void Wounded()
    {
        Health points;
        points.Observe(1, 3, false);
        RUNNER_CHECK(points.Hurt(487.5f));
        int kits = 2;
        const auto spend = [&]
        {
            --kits;
            return true;
        };
        RUNNER_CHECK(points.ApplyTreatment(262.5f, 591.74f, spend));
        RUNNER_CHECK(points.Remaining() == 591.74f && kits == 1);
        RUNNER_CHECK(points.Hurt(82.f));
        RUNNER_CHECK(!points.ApplyTreatment(591.74f, 750.f, spend));
        RUNNER_CHECK(points.Remaining() == 509.74f && kits == 1);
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

    /// A queued world message cannot override a later landing or health sample.
    void Wire()
    {
        std::array<std::uint8_t, Event::Short + 4> frame = {};
        protocol::Write(frame, 14, 0xFFFFFFFFu);
        protocol::Write(frame, 18, 1150.f);
        protocol::Write(frame, 22, 50.f);
        for (const auto kind : { 10, 11, 12 })
        {
            frame[8] = static_cast<std::uint8_t>(kind);
            for (unsigned i = 0; i <= 255; ++i)
            {
                frame[12] = static_cast<std::uint8_t>(i);
                RUNNER_CHECK(!protocol::RecordSize(protocol::Kind::World, frame));
            }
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
    const Suite Revivals(BRUNNER_TEST_NAME, "respawn-health", Respawn);   ///< Per-difficulty recovery.
    const Suite Kits(BRUNNER_TEST_NAME, "kit-amounts", Pouch);            ///< Exact healing.
    const Suite Measured(BRUNNER_TEST_NAME, "wounded", Wounded);          ///< Native fractional health.
    const Suite Invalid(BRUNNER_TEST_NAME, "invalid-hit", Inputs);        ///< Nonfinite damage.
    const Suite Packets(BRUNNER_TEST_NAME, "wire", Wire);                 ///< Packet framing.
}
