#include <multiplayer/campaign/Contact.hpp>
#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Volume.hpp>

#include <runner/tests/Suite.hpp>

#include <algorithm>
#include <limits>

namespace
{
    using namespace multiplayer;
    using namespace multiplayer::protocol;
    using campaign::Event;
    using campaign::Operation;
    using runner::tests::Suite;
    using Sample = std::array<std::uint8_t, StateSize>;

    /// @return A moving player at the edge of the first streaming unit.
    Sample Crossing()
    {
        Player player = {};
        player.Ready = player.InMission = player.Playing = 1;
        player.Level = 3;
        player.Unit = player.NextActive = 1;
        player.Waiting = 2;
        player.Stance = Player::ImpactReports | Player::Crouched | Player::Firing;
        player.Feet = { 200, 18, -8 };
        player.Movement = { 1, 0, 0 };
        player.SampleTime = 65532;
        player.Gauge.SetHealth(.5f);
        player.Gauge.SetPacks(2);
        player.Speed = 6.5f;
        player.Yaw = -180;
        player.Pitch = 90;
        Sample data = {};
        EncodeState(data, player, { 7, 1, 43, 15 });
        return data;
    }

    /// @param data Rejected sample. The receiver's last pose and reliable receipts must survive.
    void Reject(Bytes data)
    {
        Player player = {};
        player.Load = 9;
        player.Feet[0] = -10;
        Receipts receipts = { 5, 2, 15, 4 };
        RUNNER_CHECK(!DecodeState(data, player, receipts));
        RUNNER_CHECK(player.Load == 9 && player.Feet[0] == -10);
        RUNNER_CHECK(receipts.Token == 5 && receipts.Next == 2 && receipts.Shots == 15 && receipts.World == 4);
    }

    /// Check every possible truncation and an extra byte after the server clock.
    void Lengths()
    {
        const auto data = Crossing();
        for (std::size_t size = 0; size < data.size(); ++size)
            Reject(Bytes(data).first(size));
        std::array<std::uint8_t, StateSize + 1> oversized = {};
        std::copy(data.begin(), data.end(), oversized.begin());
        Reject(oversized);
        Player player;
        Receipts receipts;
        RUNNER_CHECK(DecodeState(data, player, receipts));
        RUNNER_CHECK(player.Speed == 6.5f && player.Yaw == -180 && player.Pitch == 90);
        RUNNER_CHECK(receipts.Shots == 43 && receipts.World == 15 && player.SampleTime == 65532);
        RUNNER_CHECK(player.Gauge.Health() == 32 && player.Gauge.Packs() == 2);
        for (unsigned packs = 0; packs < 4; ++packs)
        {
            for (unsigned points = 0; points <= Vitals::Full; ++points)
            {
                auto encoded = data;
                player.Gauge.SetPacks(packs);
                player.Gauge.SetHealth(static_cast<float>(points) / Vitals::Full);
                EncodeState(encoded, player, receipts);
                Player decoded;
                RUNNER_CHECK(DecodeState(encoded, decoded, receipts));
                RUNNER_CHECK(decoded.Gauge.Packs() == packs && decoded.Gauge.Health() == points);
            }
        }
        player.Gauge.SetHealth(.00001f);
        RUNNER_CHECK(player.Gauge.Health() == 1);
        player.Gauge.SetHealth(std::numeric_limits<float>::quiet_NaN());
        RUNNER_CHECK(!player.Gauge.Health() && player.Gauge.Packs() == 3);
    }

    /// Negative transitions and out-of-range flags cannot release a streaming barrier.
    void Transitions()
    {
        for (unsigned field : { 64, 70, 72, 73, 74, 76, 77, 78, 79 })
        {
            auto data = Crossing();
            data[field] = 255;
            Reject(data);
        }
        for (unsigned field : { 69, 72, 73 })
        {
            auto data = Crossing();
            data[field] = 0;
            Reject(data);
        }
        for (unsigned target : { 1, 3, 255 })
        {
            auto data = Crossing();
            data[71] = static_cast<std::uint8_t>(target);
            Reject(data);
        }
    }

    /// Every action may coexist with all four non-action flags. Two actions cannot share a pose.
    void Actions()
    {
        for (unsigned bits = 0; bits < 256; ++bits)
        {
            auto data = Crossing();
            data[68] = static_cast<std::uint8_t>(bits);
            Player player;
            Receipts receipts;
            const auto action = bits & Player::Action;
            const bool allowed = !action || action == Player::Firing || action == Player::Striking || action == Player::Reloading || action == Player::Throwing;
            RUNNER_CHECK(DecodeState(data, player, receipts) == allowed);
            if (allowed)
                RUNNER_CHECK(player.Stance == bits);
        }
    }

    /// Check every camera, movement and world coordinate individually, including finite overflow risks.
    void SpatialBounds()
    {
        constexpr auto Infinity = std::numeric_limits<float>::infinity();
        for (std::size_t offset = 87; offset <= 167; offset += 4)
        {
            for (float invalid : { Infinity, -Infinity, std::numeric_limits<float>::quiet_NaN(), 1.e25f, -1.e25f })
            {
                auto data = Crossing();
                Write(data, offset, invalid);
                Reject(data);
            }
            const float outside = [offset]
            {
                if (offset == 167)
                    return 90.1f;
                if (offset == 163)
                    return 180.1f;
                if (offset == 159)
                    return 6.501f;
                return offset >= 123 && offset < 147 ? 32769.f : 1.01f;
            }();
            auto data = Crossing();
            Write(data, offset, outside);
            Reject(data);
            Write(data, offset, -outside);
            Reject(data);
        }
    }

    /// Check all eight-bit mission generations, especially generation zero after a wrap.
    void Retries()
    {
        for (auto kind : { Operation::Death, Operation::Prop, Operation::Script, Operation::Motion, Operation::Projectile, Operation::Flow,
                           Operation::Objective, Operation::Impact, Operation::Item })
        {
            Event event(kind);
            for (unsigned attempt = 0; attempt < 256; ++attempt)
            {
                const auto load = static_cast<std::uint8_t>(attempt);
                event.Address(1, load);
                RUNNER_CHECK(event.Targets(load));
                RUNNER_CHECK(!event.Targets(static_cast<std::uint8_t>(load - 1)));
                RUNNER_CHECK(!event.Targets(static_cast<std::uint8_t>(load + 1)));
            }
        }
    }

    /// Every guest may act only as itself, and only server decisions may reach the other guests.
    void Authority()
    {
        for (unsigned code = 0; code <= 255; ++code)
        {
            const auto type = static_cast<Operation>(code);
            Event event(type);
            for (std::uint8_t slot = 1; slot < Capacity; ++slot)
            {
                for (std::uint8_t actor = 0; actor <= Capacity; ++actor)
                {
                    event.Data[8] = actor;
                    RUNNER_CHECK(!event.Authorized(slot, 0));
                    RUNNER_CHECK(!event.Authorized(slot, slot));
                    RUNNER_CHECK(!event.Authorized(slot, slot == 1 ? 2 : 1));
                    RUNNER_CHECK(!event.Authorized(Unassigned, slot));
                    RUNNER_CHECK(!event.Authorized(0, Unassigned));
                }
                event.Data[8] = slot;
                RUNNER_CHECK(event.Authorized(0, slot) == (type == Operation::Projectile));
                event.Data[8] = 0;
                const bool decision = type >= Operation::Death && type <= Operation::Item;
                RUNNER_CHECK(event.Authorized(0, slot) == decision);
                if (type == Operation::Wound)
                {
                    event.Data[7] = slot;
                    RUNNER_CHECK(event.Authorized(0, slot));
                    RUNNER_CHECK(!event.Authorized(0, slot == 1 ? 2 : 1));
                    RUNNER_CHECK(!event.Authorized(1, slot));
                    event.Data[7] = 0;
                }
            }
        }
    }

    /// Lost, paused, loading and incapacitated players cannot collect objectives from an old sample.
    void Collectors()
    {
        using campaign::Contact;
        Player server;
        Receipts receipts;
        RUNNER_CHECK(DecodeState(Crossing(), server, receipts));
        RUNNER_CHECK(Contact::Eligible(server, server, 250));
        RUNNER_CHECK(!Contact::Eligible(server, server, 251));
        RUNNER_CHECK(!Contact::Eligible(server, server, UINT64_MAX));
        for (auto field : { &Player::Ready, &Player::InMission, &Player::Playing, &Player::Joining, &Player::Down,
                            &Player::Level, &Player::Difficulty, &Player::Unit })
        {
            auto guest = server;
            guest.*field ^= 1;
            RUNNER_CHECK(!Contact::Eligible(guest, server, 0));
        }
    }

    /// Pickups directly overhead or below a floor must stay where they are.
    void PickupReach()
    {
        using campaign::Contact;
        const Vector feet = { 4, 0, -6 };
        RUNNER_CHECK(Contact::Touches(feet, { 4, 0, -6, 1 }));
        RUNNER_CHECK(Contact::Touches(feet, { 5.25f, 1.8f, -6, 1 }));
        RUNNER_CHECK(!Contact::Touches(feet, { 5.26f, 0, -6, 1 }));
        RUNNER_CHECK(!Contact::Touches(feet, { 4, 0, -7.26f, 1 }));
        RUNNER_CHECK(!Contact::Touches(feet, { 4.9f, 0, -6.9f, 1 }));
        RUNNER_CHECK(!Contact::Touches(feet, { 4, 1.81f, -6, 1 }));
        RUNNER_CHECK(!Contact::Touches(feet, { 4, -1.81f, -6, 1 }));
    }

    /// Sweep both directions and keep the actor's stance independent of the local camera.
    void ScriptEvidence()
    {
        const std::array<std::array<float, 4>, 4> frame = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };
        const Vector minimum = { -.1f, .7f, -1.f };
        const Vector maximum = { .1f, 1.f, 1.f };
        const campaign::Volume box(frame, maximum);
        const Vector a = { -1, 0, 0 };
        const Vector b = { 1, 0, 0 };
        RUNNER_CHECK(box.Crosses(a, b, minimum, 1.65f, false));
        RUNNER_CHECK(box.Crosses(b, a, minimum, 1.65f, false));
        RUNNER_CHECK(!box.Crosses(a, b, minimum, 1.2f, false));
        RUNNER_CHECK(!box.Crosses(a, b, minimum, 1.65f, true));
        RUNNER_CHECK(box.Crosses(a, {}, minimum, 1.65f, true));
        RUNNER_CHECK(box.Crosses({}, {}, minimum, 1.65f, false));
        RUNNER_CHECK(!box.Crosses(a, { 1, 0, 3 }, minimum, 1.65f, false));
        RUNNER_CHECK(!box.Crosses(a, b, minimum, 0, false));
        RUNNER_CHECK(!box.Crosses(a, b, minimum, std::numeric_limits<float>::quiet_NaN(), false));
    }

    /// Old unaddressed formats must never stand in for an active load.
    void Unaddressed()
    {
        for (auto kind : { Operation::Death, Operation::Prop, Operation::Script, Operation::Motion, Operation::Projectile })
        {
            Event event(kind);
            RUNNER_CHECK(!event.Targets(0));
            event.Data[21] = 2;
            RUNNER_CHECK(!event.Targets(0));
        }
        for (auto kind : { Operation::Flow, Operation::Objective })
        {
            Event event(kind);
            Write(event.Data, 18, std::uint16_t(0xFFFF));
            RUNNER_CHECK(!event.Targets(0) && !event.Targets(255));
        }
    }

    const Suite Paths(BRUNNER_TEST_NAME, "script-evidence", ScriptEvidence);    ///< Actor height, endpoint and swept volume boundaries.
    const Suite Routes(BRUNNER_TEST_NAME, "world-authority", Authority);        ///< Every opcode, sender and claimed actor.
    const Suite Intel(BRUNNER_TEST_NAME, "objective-collectors", Collectors);   ///< Eligible remote contacts.
    const Suite Reach(BRUNNER_TEST_NAME, "objective-reach", PickupReach);       ///< Pickup contact volume.
    const Suite Sizes(BRUNNER_TEST_NAME, "state-lengths", Lengths);             ///< Partial and oversized samples.
    const Suite Gates(BRUNNER_TEST_NAME, "streaming-transitions", Transitions); ///< Invalid gate requests.
    const Suite Stances(BRUNNER_TEST_NAME, "action-combinations", Actions);     ///< All stance bytes.
    const Suite Bounds(BRUNNER_TEST_NAME, "spatial-bounds", SpatialBounds);     ///< All float lanes.
    const Suite Generations(BRUNNER_TEST_NAME, "retry-wrap", Retries);          ///< Adjacent mission loads.
    const Suite Stamps(BRUNNER_TEST_NAME, "missing-address", Unaddressed);      ///< Legacy stamps.
}
