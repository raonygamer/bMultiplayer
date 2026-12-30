#include <multiplayer/campaign/Sightline.hpp>
#include <multiplayer/campaign/WorldItems.hpp>

#include <foundry/black/Collision.hpp>
#include <foundry/fixes/PickupPool.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using foundry::fixes::PickupPool;

    namespace
    {
        constexpr std::uint64_t SamplePeriod = 67; ///< At most 15 observations per second per moving pickup.

        /// @param pickup Active model in BLACK's world.
        /// @return World axes with the homogeneous components removed.
        Joint Frame(const black::Pickup& pickup) noexcept
        {
            const auto& basis = pickup.Basis;
            const auto& position = pickup.Position;
            return { basis[0].Direction, basis[1].Direction, basis[2].Direction, { position[0], position[1], position[2] } };
        }

        /// @param pickup Donated item in the host solver.
        /// @param elapsed Milliseconds since its last observation.
        /// @param supported Duration of consecutive observations at ground height.
        /// @note A weapon's rounded hull can rock indefinitely on flat ground. Dissipate
        ///       low-speed rolling motion without pinning the body or changing shared materials.
        void ResistRolling(const black::Pickup& pickup, std::uint64_t elapsed, std::uint64_t supported) noexcept
        {
            const auto assembly = pickup.Physics->Assembly;
            if (!assembly || !assembly->Count || !assembly->Fixtures)
                return;
            const auto body = assembly->Fixtures->Body;
            if (!body || !body->World || body->RestCount >= body->World->RestSteps)
                return;
            const float step = body->World->Step;
            if (!(step > 0.f && step < .25f))
                return;
            const auto& velocity = body->Linear;
            const auto speed = velocity[0] * velocity[0] + velocity[1] * velocity[1] + velocity[2] * velocity[2];
            if (speed > step * step)
                return;
            // A resting rifle can alternate between two contact points and
            // reset the solver's counter on each change. Only finish an
            // existing rest attempt, below BLACK's own wake speed (0x1E45F3).
            const auto& spin = body->Angular;
            const float angular = spin[0] * spin[0] + spin[1] * spin[1] + spin[2] * spin[2];
            if (supported >= 800 && body->RestCount && speed < .05f * step * step && angular < .25f * step * step)
            {
                body->Linear = {};
                body->Angular = {};
                body->RestCount = body->World->RestSteps;
                return;
            }
            const float retain = std::exp(-.012f * static_cast<float>(elapsed));
            for (auto& component : body->Angular)
                component *= retain;
            body->Linear[0] *= retain;
            body->Linear[2] *= retain;
        }

        /// @param sight Reused mission collision query.
        /// @param pickup Unscripted, moving drop tracked by the server.
        /// @param previous Last observed model origin.
        /// @param position Current model origin sent to guests.
        /// @note A rifle crossing the Veblensk slope can fall indefinitely once
        ///       its centre passes under the sector's collision surface.
        void RecoverBuriedDrop(Sightline& sight, black::Pickup& pickup, const Vector& previous, Vector& position)
        {
            if (!black::Pickup::Refresh || !pickup.Physics || previous[1] - position[1] < .04f)
                return;
            const auto assembly = pickup.Physics->Assembly;
            if (!assembly || assembly->Count != 1 || !assembly->Fixtures)
                return;
            const auto body = assembly->Fixtures->Body;
            auto* world = black::World::Get();
            if (!world || world->Transition || !body || !body->World || !(body->Linear[1] < 0.f))
                return;

            // Allow for a partially buried initial placement. Probe the new
            // horizontal position so a drop can fall clear of a ledge. Ignore
            // props, steep faces and the first eight centimetres of contact.
            const Vector from{ position[0], previous[1] + .65f, position[2] };
            const Vector to{ position[0], position[1] + .08f, position[2] };
            black::WorldHit floor{};
            if (sight.Clear(*world, from, to, &floor) || floor.Entity || floor.Sector < 0 || !(floor.Normal[1] >= .6f) ||
                !(floor.Point[1] >= to[1] && floor.Point[1] <= from[1]))
                return;

            // BLACK seeds the next step from the pickup frame. Updating the
            // solver position alone lasts one tick. Leave spin and lateral
            // motion to the same body and refresh the pickup's spatial node.
            const float height = floor.Point[1] + .18f;
            body->Linear[1] = 0.f;
            pickup.Position[1] = height;
            position[1] = height;
            black::Pickup::Refresh(foundry::GPointer<black::Pickup>::Of(&pickup), foundry::GPointer<black::World>::Of(world));
        }

        /// @param previous Last pose sent to the guests.
        /// @param next Current native physics result.
        /// @param axes Quantized orientation of the new pose.
        /// @return True outside the solver's resting noise.
        bool Changed(const Parcel& previous, const Joint& next, const PackedBasis& axes) noexcept
        {
            for (unsigned i = 0; i < 3; ++i)
                if (std::abs(next.Position[i] - previous.Point[i]) > .001f || std::abs(axes.Up[i] - previous.Basis.Up[i]) > 48 ||
                    std::abs(axes.Forward[i] - previous.Basis.Forward[i]) > 48)
                    return true;
            return false;
        }
    }

    void WorldItems::Observe(Placed& placed, black::Pickup& pickup)
    {
        const auto elapsed = clock - placed.Sample;
        if (elapsed < SamplePeriod)
            return;
        placed.Sample = clock;
        auto frame = Frame(pickup);
        PackedBasis axes;
        if (!axes.Encode(frame) || !Changed(placed.Item, frame, axes) || !std::ranges::all_of(frame.Position, [](float value)
        {
            return std::abs(value) < 100000.f;
        }))
            return;
        RecoverBuriedDrop(sight, pickup, placed.Item.Point, frame.Position);
        if (pickup.Physics && elapsed <= 200 && std::abs(frame.Position[1] - placed.Item.Point[1]) < .014f)
        {
            placed.Supported += elapsed;
            if (placed.Supported >= 300)
                ResistRolling(pickup, elapsed, placed.Supported);
        }
        else
            placed.Supported = 0;
        placed.Item.Point = frame.Position;
        placed.Item.Basis = axes;
        if (!placed.Reserved)
            Publish(Exchange::Move, placed.Item);
    }

    void WorldItems::Move(const Parcel& update)
    {
        if (!black::Pickup::Refresh)
            return;
        auto& manager = **black::PickupManager::Current;
        if (const auto entry = drops.find(update.Key); entry != drops.end())
        {
            const auto index = entry->second;
            auto& placed = *ground[index];
            auto* pickup = PickupPool::Find(manager, index);
            if (!pickup || !placed.Matches(*pickup) || pickup->Physics)
                return;
            placed.From = Frame(*pickup);
            placed.Item.Point = update.Point;
            placed.Item.Basis = update.Basis;
            placed.Sample = clock;
            placed.Moving = true;
            if (!synced)
                Follow(placed, *pickup);
            return;
        }
        for (auto& placed : waiting)
        {
            auto& item = placed.Item;
            if (item.Key == update.Key)
            {
                item.Point = update.Point;
                item.Basis = update.Basis;
                break;
            }
        }
    }

    void WorldItems::Follow(Placed& placed, black::Pickup& pickup)
    {
        Joint target{ .Position = placed.Item.Point };
        if (pickup.Physics || !placed.Item.Basis.Decode(target))
        {
            placed.Moving = false;
            return;
        }
        const auto elapsed = clock - placed.Sample;
        placed.Moving = synced && elapsed < SamplePeriod;
        const auto frame = placed.Moving ? Joint::Blend(placed.From, target, static_cast<float>(elapsed) / SamplePeriod) : target;
        pickup.Basis[0].Direction = frame.Right;
        pickup.Basis[1].Direction = frame.Up;
        pickup.Basis[2].Direction = frame.Forward;
        std::ranges::copy(frame.Position, pickup.Position.begin());
        black::Pickup::Refresh(foundry::GPointer<black::Pickup>::Of(&pickup), foundry::GPointer<black::World>::Of(black::World::Get()));
    }
}
