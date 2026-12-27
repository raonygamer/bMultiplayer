#include <multiplayer/campaign/Events.hpp>

#include <runner/tests/Suite.hpp>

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

    /// Check every possible truncation and an extra byte after the last receipt.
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
        RUNNER_CHECK(receipts.Shots == 43 && receipts.World == 15);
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
        for (auto kind : { Operation::Death, Operation::Prop, Operation::Projectile, Operation::Melee, Operation::Flow,
                           Operation::Objective, Operation::Crossing, Operation::Impact, Operation::Item })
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

    /// Old unaddressed formats must never stand in for an active load.
    void Unaddressed()
    {
        for (auto kind : { Operation::Death, Operation::Prop, Operation::Projectile, Operation::Melee })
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

    const Suite Sizes(BRUNNER_TEST_NAME, "state-lengths", Lengths);             ///< Partial and oversized samples.
    const Suite Gates(BRUNNER_TEST_NAME, "streaming-transitions", Transitions); ///< Invalid gate requests.
    const Suite Stances(BRUNNER_TEST_NAME, "action-combinations", Actions);     ///< All stance bytes.
    const Suite Bounds(BRUNNER_TEST_NAME, "spatial-bounds", SpatialBounds);     ///< All float lanes.
    const Suite Generations(BRUNNER_TEST_NAME, "retry-wrap", Retries);          ///< Adjacent mission loads.
    const Suite Stamps(BRUNNER_TEST_NAME, "missing-address", Unaddressed);      ///< Legacy stamps.
}
