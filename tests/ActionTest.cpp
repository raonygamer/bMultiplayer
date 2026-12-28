#include <multiplayer/campaign/EnemyFocus.hpp>
#include <multiplayer/campaign/Launch.hpp>
#include <multiplayer/campaign/Melee.hpp>
#include <multiplayer/campaign/Shot.hpp>

#include <foundry/black/ResourceKey.hpp>
#include <runner/tests/Suite.hpp>

#include <bit>
#include <cmath>
#include <limits>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::campaign;
    using black::ResourceKey;
    using runner::tests::Suite;
    constexpr std::uint64_t Owner = 82ull << 32; ///< Synthetic assigned identity.

    /// Horizontal, elevated and crouched swings use the actual capsule dimensions.
    void Contact()
    {
        constexpr Vector Eye = { 0, 1.45f, 0 };
        constexpr Vector Ahead = { 0, 0, 1 };
        const auto standing = Melee::Contact(Eye, Ahead, { 0, 0, 1.4f }, 1, 1.65f);
        RUNNER_CHECK(standing && (*standing)[2] > .9f && (*standing)[2] < 1.f);
        // Each participant has the same unobstructed reach in both directions.
        const auto east = Melee::Contact(Eye, { .97f, -.24f, 0 }, { 1.4f, 0, 0 }, 1, 1.65f);
        const auto west = Melee::Contact({ 1.4f, 1.45f, 0 }, { -.97f, -.24f, 0 }, {}, 1, 1.65f);
        RUNNER_CHECK(east && west && (*east)[0] < 1.f && (*west)[0] > .4f);
        RUNNER_CHECK(std::abs((*east)[0] + (*west)[0] - 1.4f) < .001f);
        RUNNER_CHECK(!Melee::Contact(Eye, Ahead, { 0, 0, 1.501f }, 1, 1.65f));
        RUNNER_CHECK(!Melee::Contact(Eye, Ahead, { 0, 0, 1.4f }, 1, 1.2f));
        RUNNER_CHECK(Melee::Contact(Eye, { 0, -.6f, .8f }, { 0, 0, 1.1f }, 1, 1.2f));
        RUNNER_CHECK(!Melee::Contact(Eye, Ahead, { 0, 0, -.01f }, 1, 1.65f));
        RUNNER_CHECK(!Melee::Contact(Eye, Ahead, { 1.1f, 0, .5f }, 1, 1.65f));
        RUNNER_CHECK(!Melee::Contact(Eye, Ahead, { 0, 3, .5f }, 1, 1.65f));
    }

    /// Reject malformed rays and non-human shapes before any native collision query.
    void InvalidContact()
    {
        constexpr Vector Eye = { 1, 1, 1 };
        constexpr Vector Ahead = { 0, 0, 1 };
        constexpr Vector Feet = { 1, 0, 2 };
        for (float bad : { -1.f, 0.f, 100.f, std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity() })
        {
            RUNNER_CHECK(!Melee::Contact(Eye, { 0, 0, bad }, Feet, 1, 1.65f));
            RUNNER_CHECK(!Melee::Contact(Eye, Ahead, Feet, bad, 1.65f));
            RUNNER_CHECK(!Melee::Contact(Eye, Ahead, Feet, 1, bad));
        }
    }

    /// Server time alone controls the next action regardless of button or weapon changes.
    void Pace()
    {
        FireCadence window;
        RUNNER_CHECK(window.Accept(82, 2000, .35f));
        for (unsigned time = 0; time < 2350; ++time)
            RUNNER_CHECK(!window.Accept(82, time, .01f));
        RUNNER_CHECK(window.Accept(82, 2350, .35f));
        RUNNER_CHECK(window.Accept(82, 90000, .35f));
        RUNNER_CHECK(!window.Accept(82, 90000, .35f));
    }

    /// A downed server's native enemies still shoot. A dead or loading player cannot.
    void Roles()
    {
        Player shooter = {};
        shooter.InMission = shooter.Ready = 1;
        Launch shot = {};
        shot.Transform[3][3] = 1;
        for (unsigned side = 0; side < 256; ++side)
        {
            shot.Side = static_cast<std::uint8_t>(side);
            shooter.Joining = shooter.Down = 0;
            RUNNER_CHECK(shot.Matches(shooter, 0) == (side == 0 || side == 1 || side == 3));
            RUNNER_CHECK(shot.Matches(shooter, 1) == (side == 3));
            shooter.Down = 1;
            RUNNER_CHECK(shot.Matches(shooter, 0) == (side == 0 || side == 1));
            RUNNER_CHECK(!shot.Matches(shooter, 1));
            shooter.Down = 0;
            shooter.Joining = 1;
            RUNNER_CHECK(!shot.Matches(shooter, 1));
        }
    }

    /// Launch from the simulated eye, with a separate mechanism and server-owned speed for each fire mode.
    void Trajectories()
    {
        using protocol::Action;
        const auto rifle = *ResourceKey::Encode("BG1_AK1");
        const auto launcher = *ResourceKey::Encode("BG1_GRL");
        const auto secondary = *ResourceKey::Encode("BG1_BNS");
        const auto rocket = *ResourceKey::Encode("BG1_RPG");
        std::minstd_rand random(17);
        Player player = {};
        player.Playing = player.Ready = player.InMission = 1;
        player.View[0] = { 1, 0, 0 };
        player.View[1] = { 0, 1, 0 };
        player.View[2] = { 0, 0, 1 };
        player.View[3] = { 0, 1.45f, 0 };
        Launch shot;
        for (auto key : { rifle, launcher, secondary, rocket })
            for (unsigned code = 0; code <= static_cast<unsigned>(Action::Count); ++code)
            {
                const auto action = static_cast<Action>(code);
                const bool permitted = (action == Action::Throw && key != secondary) ||
                                       (action == Action::Launch && (key == rocket || key == launcher)) ||
                                       (action == Action::Secondary && key == secondary);
                RUNNER_CHECK(shot.Aim(player.View, action, key, 50, Owner, random) == permitted);
                if (permitted)
                    RUNNER_CHECK(shot.Matches(player, Capacity - 1));
            }
        RUNNER_CHECK(!shot.Aim(player.View, Action::Launch, rocket, 26, 0, random));
        RUNNER_CHECK(shot.Aim(player.View, Action::Launch, rocket, 26, Owner, random));
        RUNNER_CHECK(std::bit_cast<std::uint64_t>(shot.Effect) == Owner);
        RUNNER_CHECK(shot.Transform[0][0] == -1 && shot.Velocity[2] > 25.99f);
        RUNNER_CHECK(shot.Aim(player.View, Action::Secondary, secondary, 60, Owner, random));
        RUNNER_CHECK(shot.Velocity[2] == 60 && shot.Transform[3][2] == .88f && !shot.Effect[1]);
        for (const float speed : { -1.f, 0.f, 501.f, std::numeric_limits<float>::quiet_NaN() })
            RUNNER_CHECK(!shot.Aim(player.View, Action::Launch, launcher, speed, Owner, random));
        for (const float pitch : { -.8f, 0.f, .8f })
        {
            player.View[2] = { 0, pitch, std::sqrt(1.f - pitch * pitch) };
            player.View[1] = { 0, player.View[2][2], -pitch };
            RUNNER_CHECK(shot.Aim(player.View, Action::Throw, rifle, 0, 0, random));
            const auto speed = std::hypot(shot.Velocity[0], shot.Velocity[1] - 1, shot.Velocity[2]);
            RUNNER_CHECK(std::abs(speed - (19.f + 12 * pitch)) < .0001f);
            RUNNER_CHECK(shot.Matches(player, 1));
        }
        player.View[2] = {};
        RUNNER_CHECK(!shot.Aim(player.View, Action::Throw, rifle, 0, 0, random));
    }

    /// The title consumes all four lanes. Reject invalid homogeneous coordinates, effect words and travel.
    void Fields()
    {
        Player player = {};
        player.Ready = player.InMission = 1;
        Launch sample = {};
        sample.Type = Launch::Kind::Hand;
        sample.Side = 3;
        sample.Transform[3][3] = 1;
        sample.Velocity[2] = 24.f;
        RUNNER_CHECK(sample.Matches(player, 1));
        for (unsigned axis = 0; axis < 4; ++axis)
        {
            auto damaged = sample;
            damaged.Velocity[axis] = std::numeric_limits<float>::quiet_NaN();
            RUNNER_CHECK(!damaged.Matches(player, 1));
            for (unsigned row = 0; row < 4; ++row)
            {
                damaged = sample;
                damaged.Transform[row][axis] = std::numeric_limits<float>::infinity();
                RUNNER_CHECK(!damaged.Matches(player, 1));
            }
        }
        sample.Effect[1] = 1;
        RUNNER_CHECK(!sample.Matches(player, 1));
        sample.Effect = {};
        sample.Velocity[2] = 120;
        RUNNER_CHECK(!sample.Matches(player, 1));
        sample.Type = Launch::Kind::Rocket;
        RUNNER_CHECK(sample.Matches(player, 1));
        sample.Transform[3][0] = 5;
        RUNNER_CHECK(!sample.Matches(player, 1));
    }

    /// Keep guest launchers tied to their actual primary or underbarrel weapon.
    void Weapons()
    {
        Launch shot = {};
        for (auto name : { "BG1_RPG", "BG1_GRL", "BG1_BNS", "BG1_GK1", "BG1_SNR" })
        {
            const auto key = *ResourceKey::Encode(name);
            shot.Type = Launch::Kind::Rocket;
            RUNNER_CHECK(shot.Supports(key) == (key == *ResourceKey::Encode("BG1_RPG")));
            shot.Type = Launch::Kind::Launcher;
            RUNNER_CHECK(shot.Supports(key) == (key == *ResourceKey::Encode("BG1_GRL") || key == *ResourceKey::Encode("BG1_BNS")));
        }
    }

    /// An occupied seat keeps its firing budget across local reloads, readiness changes and weapon swaps.
    void Sustained()
    {
        FireCadence cadence;
        RUNNER_CHECK(!cadence.Accept(0, 300, .1f));
        RUNNER_CHECK(cadence.Accept(18, 300, .1f));
        RUNNER_CHECK(!cadence.Accept(18, 300, .1f));
        for (unsigned time = 300; time < 400; ++time)
        {
            RUNNER_CHECK(!cadence.Accept(18, time, .01f));
            RUNNER_CHECK(!cadence.Accept(0, time, .1f));
            RUNNER_CHECK(!cadence.Accept(19, time, std::numeric_limits<float>::infinity()));
            RUNNER_CHECK(!cadence.Accept(18, time, .1f));
        }
        RUNNER_CHECK(cadence.Accept(18, 400, .1f));
        RUNNER_CHECK(cadence.Accept(19, 400, .1f));
        RUNNER_CHECK(!cadence.Accept(19, 400, .01f));
        RUNNER_CHECK(!cadence.Accept(19, 400, .1f));
        unsigned accepted = 0;
        for (unsigned time = 1000; time < 11000; ++time)
            accepted += cadence.Accept(19, time, .08f);
        RUNNER_CHECK(accepted == 125);
        RUNNER_CHECK(cadence.Accept(19, 40000, .1f));
        RUNNER_CHECK(!cadence.Accept(19, 40000, .1f));
    }

    /// Client-supplied flight speed, maximum reach, fire type and suppressor cannot override the server.
    void Ballistics()
    {
        for (unsigned pool = 0; pool < 16; ++pool)
            for (unsigned mode = 0; mode < 16; ++mode)
                for (bool suppressed : { false, true })
                {
                    Shot shot = {};
                    shot.Flags = 3;
                    shot.Mode = 3;
                    shot.Range = 4000;
                    shot.Speed = 2000;
                    shot.SetBallistics(pool, mode, 150, suppressed);
                    RUNNER_CHECK(shot.Speed == (pool == 6 ? 288.f : 144.f));
                    RUNNER_CHECK(shot.Range == 150);
                    RUNNER_CHECK(shot.Mode == (mode == 4 ? 3 : 1));
                    RUNNER_CHECK(shot.Flags == (suppressed ? 3 : 2));
                    shot.SetBallistics(pool, mode, 200, suppressed);
                    RUNNER_CHECK(shot.Range == 150);
                }
    }

    /// The server generates every ray from a single eye and rejects unusable bases.
    void Spread()
    {
        std::minstd_rand random(7);
        Player player = {};
        player.View[0] = { 0, 0, -1 };
        player.View[1] = { 0, 1, 0 };
        player.View[2] = { 1, 0, 0 };
        player.View[3] = { 10, 1.45f, -5 };
        Shot shot = {};
        RUNNER_CHECK(shot.Scatter(player.View, 1, 0, random));
        const auto first = shot.Pellets[0];
        RUNNER_CHECK(first.Direction[0] == 1 && first.Direction[1] == 0 && first.Direction[2] == 0 && first.Direction[3] == 0);
        for (unsigned n = 1; n <= 16; ++n)
        {
            RUNNER_CHECK(shot.Scatter(player.View, n, .16f, random));
            RUNNER_CHECK(shot.Count == n);
            for (unsigned i = 0; i < n; ++i)
            {
                const auto& pellet = shot.Pellets[i];
                RUNNER_CHECK(pellet.Origin == first.Origin && pellet.Origin[3] == 1);
                const auto& ray = pellet.Direction;
                RUNNER_CHECK(ray[0] > .99f && ray != first.Direction);
                RUNNER_CHECK(std::abs(ray[1]) <= .08f && std::abs(ray[2]) <= .08f);
                RUNNER_CHECK(std::abs(std::hypot(ray[0], ray[1], ray[2]) - 1.f) < .00001f);
            }
        }
        RUNNER_CHECK(!shot.Scatter(player.View, 0, .2f, random));
        RUNNER_CHECK(!shot.Scatter(player.View, 17, .2f, random));
        RUNNER_CHECK(!shot.Scatter(player.View, 2, std::numeric_limits<float>::quiet_NaN(), random));
        player.View[2] = {};
        RUNNER_CHECK(!shot.Scatter(player.View, 1, 0, random) && !shot.Count);
    }

    /// A full packet cannot contain multiple origins, opposing directions, invalid lanes or undefined flags.
    void Pellets()
    {
        Player player = {};
        player.Ready = player.InMission = player.Weapon = 1;
        Shot shot = {};
        shot.Count = 16;
        shot.Speed = 144;
        shot.Range = 80;
        shot.Pellets.fill({ { 0, 1.5f, 0, 1 }, { 0, 0, 1, 0 } });
        RUNNER_CHECK(shot.Matches(sizeof(shot), player, player));
        for (unsigned i = 0; i < shot.Count; ++i)
        {
            auto other = shot;
            other.Pellets[i].Direction[2] = -1;
            RUNNER_CHECK(!other.Matches(sizeof(shot), player, player));
            other = shot;
            other.Pellets[i].Origin[0] = 1;
            RUNNER_CHECK(!other.Matches(sizeof(shot), player, player));
            for (unsigned lane = 0; lane < 4; ++lane)
            {
                other = shot;
                other.Pellets[i].Direction[lane] = std::numeric_limits<float>::quiet_NaN();
                RUNNER_CHECK(!other.Matches(sizeof(shot), player, player));
                other = shot;
                other.Pellets[i].Origin[lane] = std::numeric_limits<float>::infinity();
                RUNNER_CHECK(!other.Matches(sizeof(shot), player, player));
            }
        }
        for (unsigned mode = 0; mode <= 255; ++mode)
        {
            shot.Mode = static_cast<std::uint8_t>(mode);
            RUNNER_CHECK(shot.Matches(sizeof(shot), player, player) == (mode <= 3));
        }
    }

    /// Changing which player owns a body must not change its priority to an enemy.
    void Parity()
    {
        for (auto type : { 0x24u, 0x25u, 0x26u, 0x27u, 0x28u })
        {
            for (bool challenged : { false, true })
            {
                const EnemyFocus host{ type, false, challenged };
                const EnemyFocus guest{ type, true, challenged };
                const float bonus = type == 0x27 ? 100.f : 75.f;
                for (float base : { -200.f, 0.f, 50.f, 10027.f, 1000000.f })
                    RUNNER_CHECK(host.Score(base + bonus) == guest.Score(base));
                if (type == 0x27 || !challenged)
                    RUNNER_CHECK(host.Score(123.f) == 123.f);
            }
        }
    }

    /// An ordinary enemy can track its current target through small side steps.
    void Focus()
    {
        for (bool partner : { false, true })
        {
            const EnemyFocus current{ 0x24, partner, true };
            const EnemyFocus rival{ 0x24, !partner, false };
            const float locked = current.Score(50.f + (partner ? 0.f : 75.f));
            const float base = partner ? 75.f : 0.f;
            RUNNER_CHECK(locked > rival.Score(base + 3.f));
            RUNNER_CHECK(locked < rival.Score(base + 10.f));
            // A recent attack still outweighs the ordinary distance advantage.
            RUNNER_CHECK(current.Score(100.f + (partner ? 0.f : 75.f)) > rival.Score(base + 10.f));
            const EnemyFocus alone{ 0x24, partner, false };
            RUNNER_CHECK(alone.Score(50.f + (partner ? 0.f : 75.f)) == 125.f);
        }
    }

    const Suite Humans(BRUNNER_TEST_NAME, "human-priority", Parity);             ///< Host and guest classification.
    const Suite Choices(BRUNNER_TEST_NAME, "target-switching", Focus);           ///< Small movements and active threats.
    const Suite FlightRules(BRUNNER_TEST_NAME, "server-ballistics", Ballistics); ///< Stock bullet configuration.
    const Suite Rate(BRUNNER_TEST_NAME, "sustained-fire", Sustained);            ///< Long-run rate limit and slot reuse.
    const Suite Rays(BRUNNER_TEST_NAME, "server-spread", Spread);                ///< Server-generated muzzle rays.
    const Suite Buckshot(BRUNNER_TEST_NAME, "pellet-cones", Pellets);            ///< Inconsistent trigger pulls.
    const Suite Paths(BRUNNER_TEST_NAME, "launch-trajectories", Trajectories);   ///< Input-only throw, RPG and launcher.
    const Suite Lanes(BRUNNER_TEST_NAME, "launch-fields", Fields);               ///< Launch transforms.
    const Suite Close(BRUNNER_TEST_NAME, "melee-contact", Contact);              ///< Standing and crouched contacts.
    const Suite Invalid(BRUNNER_TEST_NAME, "melee-bounds", InvalidContact);      ///< Invalid shapes.
    const Suite Flood(BRUNNER_TEST_NAME, "clock", Pace);                         ///< Server pacing.
    const Suite Sides(BRUNNER_TEST_NAME, "launch-sides", Roles);                 ///< Host AI authority.
    const Suite Tools(BRUNNER_TEST_NAME, "launch-weapons", Weapons);             ///< Projectile class.
}
