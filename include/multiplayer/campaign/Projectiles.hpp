#pragma once

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Launch.hpp>

#include <foundry/black/ProjectilePool.hpp>

namespace multiplayer::campaign
{
    /// Records launches on their owner and plays them through the native pool on the other machines.
    class Projectiles
    {
    public:
        /// @param service Current session.
        /// @param channel Reliable world operations.
        /// @param population AI ownership.
        Projectiles(API& service, Events& channel, Actors& population);

        /// @param hooks Registration group owned by bFoundry.
        /// @return Whether the launch functions resolved.
        bool Install(foundry::HookGroup& hooks);

        /// @param event Received projectile record.
        /// @param local Current campaign sample.
        /// @return Whether to forward an accepted guest launch.
        bool Apply(const Event& event, const Player& local);

    private:
        /// Transform and velocity must be 16-byte aligned for BLACK's movaps loads.
        struct Arguments
        {
            black::ProjectilePool::Transform Transform; ///< Spawn frame.
            black::Vector4 Velocity;                    ///< Initial velocity.
        };

        /// @param kind Projectile class.
        /// @param side Native owner.
        /// @param pool Allocator used for this shot.
        /// @param matrix Spawn frame.
        /// @param velocity Initial velocity.
        /// @param effect Trail key or throw flag.
        /// @return Whether to perform the native launch here.
        bool Capture(Launch::Kind kind, unsigned side, foundry::GPointer<black::ProjectilePool> pool, foundry::GPointer<const black::ProjectilePool::Transform> matrix, foundry::GPointer<const black::Vector4> velocity, std::uint64_t effect);

        API& network;                           ///< Participant snapshots.
        Events& events;                         ///< Shared reliable order.
        Actors& actors;                         ///< Ownership of local AI.
        foundry::GPointer<Arguments> arguments; ///< One reusable title allocation.
        bool applying = false;                  ///< Prevent echoing a remote projectile.
        bool playerRocket = false;              ///< Override only the AI trajectory of a guest's RPG.
    };
}
