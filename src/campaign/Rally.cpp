#include <multiplayer/campaign/Rally.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// @param a First position.
        /// @param b Second position.
        /// @return Squared distance in metres.
        float Distance(const Vector& a, const Vector& b)
        {
            float distance = 0;
            for (int i = 0; i < 3; ++i)
                distance += (a[i] - b[i]) * (a[i] - b[i]);
            return distance;
        }

        /// @param feet Feet in metres.
        /// @param height Height relative to the ground.
        /// @return Corresponding point on the vertical.
        Vector At(Vector feet, float height)
        {
            feet[1] += height;
            return feet;
        }
    }

    Rally::Rally(API& party, Travel& movement) :
        travel(movement),
        network(party)
    {
    }

    void Rally::Reset() noexcept
    {
        points = generation = unit = 0;
    }

    Rally::~Rally()
    {
        foundry::GAllocator::Free(allocation);
    }

    bool Rally::Trace(World& world, const Vector& from, const Vector& to)
    {
        arguments->Start = { from[0], from[1], from[2], 0 };
        arguments->End = { to[0], to[1], to[2], 0 };
        return WorldHit::Trace(GPointer<Vector4>::Of(&arguments->Start), GPointer<Vector4>::Of(&arguments->End), GPointer<World>::Of(&world), WorldHit::Ground, 0, 0, GPointer<WorldHit>::Of(&arguments->Hit));
    }

    bool Rally::Clear(World& world, const Vector& reference, Vector& target, std::uint8_t seat)
    {
        if (!WorldHit::Trace || !Trace(world, At(target, .65f), At(target, -1.f)) || arguments->Hit.Normal[1] < .6f)
            return false;
        target[1] = arguments->Hit.Point[1] + .03f;
        if (!(std::abs(reference[1] - target[1]) < .65f))
            return false;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto* other = network.GetPlayer(slot);
            if (slot != seat && other && other->Ready && !other->Joining && !other->Down && other->Level == world.Level && Distance(other->Feet, target) < .64f)
                return false;
        }
        if ((Distance(reference, target) > .0001f && Trace(world, At(reference, .7f), At(target, .7f))) || Trace(world, At(target, .1f), At(target, 1.8f)))
            return false;
        for (int axis : { 0, 2 })
        {
            Vector a = At(target, .8f), b = a;
            a[axis] -= .3f;
            b[axis] += .3f;
            if (Trace(world, a, b))
                return false;
        }
        return true;
    }

    bool Rally::Prepare()
    {
        if (!arguments)
        {
            allocation = foundry::GAllocator::Allocate(sizeof(Arguments) + 15);
            if (!allocation)
                return false;
            arguments = GPointer<Arguments>((allocation.GetAddress() + 15) & ~15u);
            *arguments = {};
        }

        return true;
    }

    std::optional<Vector> Rally::Reenter(World& world, std::uint8_t seat, const Vector& feet)
    {
        if (world.Transition || network.GetRoom().Mode != Role::Host || !Prepare())
            return {};
        auto target = feet;
        if (!Clear(world, feet, target, seat))
            return {};
        return target;
    }

    bool Rally::Place(World& world, const Player& helper)
    {
        const auto start = Landing(world, helper, network.GetRoom().Local);
        if (!start)
            return false;
        Move(world, helper, *start);
        return true;
    }

    std::optional<Vector4> Rally::Landing(World& world, const Player& helper, std::uint8_t seat)
    {
        if (network.GetRoom().Mode != Role::Host || !Character::Place || world.Transition || helper.Unit != world.Unit || helper.Level != world.Level ||
            !std::ranges::all_of(helper.Feet, [](float value)
        {
            return std::abs(value) < 32768.f;
        }))
            return {};
        if (!Prepare())
            return {};
        Vector target = {};
        bool found = false;
        if (&helper == network.GetPlayer(0))
        {
            for (std::size_t i = 0; i < std::min(points, trail.size()); ++i)
            {
                target = trail[(points - 1 - i) % trail.size()];
                const float gap = Distance(target, helper.Feet);
                if (gap > 36)
                    break;
                if (gap > 1.44f && Clear(world, helper.Feet, target, seat))
                {
                    found = true;
                    break;
                }
            }
        }
        // Try the sides first. Stagger simultaneous joins so guests can arrive
        // before their peers' first positions without sharing the same space.
        const auto offset = (seat + Capacity - 1) % Capacity;
        const float heading = std::atan2(helper.View[2][0], helper.View[2][2]);
        if (!std::isfinite(heading))
            return {};
        constexpr std::array Steps = { 0, 4, 7, 5, 6, 1, 3, 2 };
        for (auto step : Steps)
        {
            if (found)
                break;
            const float angle = heading + (step + offset * 3) * (.25f * std::numbers::pi_v<float>);
            target = helper.Feet;
            target[0] += 1.25f * std::cos(angle);
            target[2] -= 1.25f * std::sin(angle);
            found = Clear(world, helper.Feet, target, seat);
        }
        // A wall can block most of the near circle at a mission start.
        // Check the approach as well as the landing on the wider circle.
        for (unsigned step = 0; !found && step < 16; ++step)
        {
            const float angle = heading + (step * 5 + offset * 7) * (.125f * std::numbers::pi_v<float>);
            const float x = 1.125f * std::cos(angle), z = -1.125f * std::sin(angle);
            const Vector middle = { helper.Feet[0] + x, helper.Feet[1], helper.Feet[2] + z };
            target = { middle[0] + x, middle[1], middle[2] + z };
            if (!Clear(world, helper.Feet, target, seat) || !Trace(world, At(middle, .6f), At(middle, -.6f)))
                continue;
            found = arguments->Hit.Normal[1] >= .6f;
        }
        if (!found)
            return {};
        // BLACK builds a degree-based rotation at 0x126EC. Look towards
        // the teammate from the actual landing, including trail landings.
        constexpr float Degrees = 180.f / std::numbers::pi_v<float>;
        const auto facing = std::atan2(helper.Feet[0] - target[0], helper.Feet[2] - target[2]);
        return Vector4{ target[0], target[1], target[2], facing * Degrees };
    }

    void Rally::Move(World& world, const Player& helper, const Vector4& start)
    {
        auto& body = world.Local;
        arguments->Start = start;
        Character::Place(GPointer<Character>::Of(&body), GPointer<Vector4>::Of(&arguments->Start));
        // The next player update rebuilds the camera from the controller.
        // Setting only the character transform would restore the old heading.
        body.Controls.Yaw = start[3];
        body.PreviousPosition = body.Position;
        travel.Placed(world, &helper);
        foundry::Logger::Info("multiplayer: regrouped at {:.1f} {:.1f} {:.1f} in unit {}", start[0], start[1], start[2], world.Unit);
    }

    void Rally::Observe(const Player& local)
    {
        if (generation != local.Load || unit != local.Unit)
        {
            generation = local.Load;
            unit = local.Unit;
            points = 0;
        }
        if (local.Playing && !local.Down && (!points || Distance(trail[(points - 1) % trail.size()], local.Feet) > .25f))
            trail[points++ % trail.size()] = local.Feet;
    }
}
