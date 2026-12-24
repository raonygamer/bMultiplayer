#include <multiplayer/campaign/RocketFlight.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    namespace
    {
        constexpr std::uint8_t Detonate = 8;   ///< Bit following the three-bit shooter.
        constexpr std::uint8_t Alternate = 16; ///< Second native impact effect.
        constexpr float Timeout = .32f;        ///< Bound a missing report or a divergent trajectory.
        static_assert(Capacity == Detonate);
    }

    RocketFlight::RocketFlight(std::uint8_t actor, std::uint64_t id) noexcept :
        tag(id),
        shooter(actor)
    {
    }

    bool RocketFlight::Active() const noexcept
    {
        return tag && shooter < Capacity;
    }

    Event RocketFlight::Report(const RocketContact& hit) const noexcept
    {
        Event event(Operation::RocketImpact);
        event.Data[7] = shooter | (hit.Detonate ? Detonate : 0) | (hit.Alternate ? Alternate : 0);
        protocol::Write(event.Data, 10, tag);
        protocol::Write(event.Data, 18, hit.Position);
        protocol::Write(event.Data, 30, hit.Direction);
        return event;
    }

    bool RocketFlight::Confirm(const Event& event) noexcept
    {
        if (!Active() || confirmed || event.Type() != Operation::RocketImpact || event.Actor() || event.ID() != tag || (event.Data[7] & (Capacity - 1)) != shooter)
            return false;
        const auto position = protocol::Read<Vector>(event.Data, 18);
        const auto direction = protocol::Read<Vector>(event.Data, 30);
        for (unsigned i = 0; i < 3; ++i)
            if (!(std::abs(position[i]) < 32768 && std::abs(direction[i]) < 32768))
                return false;
        contact = { position, direction, (event.Data[7] & Detonate) != 0, (event.Data[7] & Alternate) != 0 };
        confirmed = true;
        return true;
    }

    bool RocketFlight::Stop(const RocketContact& hit) noexcept
    {
        if (!stopped && !confirmed)
            contact = hit;
        stopped = true;
        return confirmed;
    }

    RocketFlight::Step RocketFlight::Update(const std::array<float, 4>& position, const std::array<float, 4>& velocity, float delta) noexcept
    {
        if (!stopped && !confirmed)
            return Step::Advance;
        elapsed += std::max(0.f, delta);
        if (elapsed >= Timeout)
            return Step::Finish;
        if (stopped)
            return confirmed ? Step::Finish : Step::Hold;

        // A delayed launch can arrive together with its answer. Let the trail
        // reach the reported point, even when the local ray misses the target.
        float distance = 0;
        float speed = 0;
        for (unsigned i = 0; i < 3; ++i)
        {
            distance += (contact.Position[i] - position[i]) * velocity[i];
            speed += velocity[i] * velocity[i];
        }
        return distance <= speed * delta ? Step::Finish : Step::Advance;
    }

    const RocketContact& RocketFlight::Result() const noexcept
    {
        return contact;
    }
}
