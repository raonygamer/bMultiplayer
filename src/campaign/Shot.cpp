#include <multiplayer/campaign/Shot.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    bool FireCadence::Ready(std::uint32_t participant, std::uint64_t now) const noexcept
    {
        return participant && (owner != participant || static_cast<double>(now) >= next);
    }

    bool FireCadence::Accept(std::uint32_t participant, std::uint64_t now, float interval) noexcept
    {
        if (!Ready(participant, now) || !std::isfinite(interval) || interval < 0)
            return false;
        const double period = std::max(20., std::round(1000000. * interval) * .001);
        const double time = static_cast<double>(now);
        // Keep the scheduled phase across frame quantization. Never bank enough
        // time for another shot on this tick, even after a long stall.
        const double carry = owner == participant && time - next < std::min(34., period * .5) ? time - next : 0.;
        next = time - carry + period;
        owner = participant;
        return true;
    }

    void Shot::SetBallistics(unsigned pool, unsigned mode, float range, bool suppressed) noexcept
    {
        Speed = pool == 6 ? 288.f : 144.f;
        Range = std::min(Range, range);
        Flags = (Flags & 2) | suppressed;
        Mode = (Mode & 1) | (mode == 4 ? 2 : 0);
    }

    bool Pellet::Aim(const ViewFrame& view, float spread, std::minstd_rand& random) noexcept
    {
        if (!(spread >= 0 && spread <= 1))
            return false;
        for (const float value : view[3])
            if (!(std::abs(value) < 32768.f))
                return false;
        const auto offset = [&]
        {
            if (!spread)
                return 0.f;
            const auto r = std::generate_canonical<float, 24>(random);
            return (r * r - .5f) * spread;
        };
        const float x = offset();
        const float y = offset();
        float square = 0;
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            const float lane = view[2][axis] + x * view[0][axis] + y * view[1][axis];
            square += lane * lane;
            Origin[axis] = view[3][axis];
            Direction[axis] = lane;
        }
        if (!(square > .5f && square < 2.f))
            return false;
        const float inverse = 1.f / std::sqrt(square);
        for (unsigned axis = 0; axis < 3; ++axis)
            Direction[axis] *= inverse;
        Origin[3] = 1;
        Direction[3] = 0;
        return true;
    }

    bool Shot::Scatter(const ViewFrame& view, unsigned count, float spread, std::minstd_rand& random) noexcept
    {
        Count = 0;
        if (!count || count > Pellets.size())
            return false;
        for (unsigned i = 0; i < count; ++i)
            if (!Pellets[i].Aim(view, spread, random))
                return false;
        Count = static_cast<std::uint8_t>(count);
        return true;
    }

    bool Shot::Matches(std::size_t length, const Player& player, const Player& local) const noexcept
    {
        if (!Count || Count > Pellets.size() || length != offsetof(Shot, Pellets) + sizeof(Pellet) * Count ||
            !player.Ready || !player.InMission || player.Joining || player.Down || player.Weapon != Type + 1 || player.Level != Level || local.Level != Level || player.Unit != local.Unit ||
            Load != player.Load || Target != local.Load || (Flags & ~3) || (Mode & ~3) ||
            !(Range > 0 && Range <= 4000 && Speed > 0 && Speed <= 2000))
            return false;
        for (unsigned i = 0; i < Count; ++i)
        {
            const auto& pellet = Pellets[i];
            float distance = 0, lengthSquared = 0, separation = 0, alignment = 0;
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                const float diff = pellet.Origin[axis] - player.Feet[axis];
                distance += diff * diff;
                const float offset = pellet.Origin[axis] - Pellets.front().Origin[axis];
                separation += offset * offset;
                alignment += pellet.Direction[axis] * Pellets.front().Direction[axis];
                lengthSquared += pellet.Direction[axis] * pellet.Direction[axis];
            }
            // One trigger pull starts at one muzzle. The native cone cannot split into unrelated rays.
            if (!(distance < 16 && separation <= .01f && alignment > .75f && std::abs(lengthSquared - 1) < .1f &&
                  std::isfinite(pellet.Origin[3]) && std::isfinite(pellet.Direction[3])))
                return false;
        }
        return true;
    }
}
