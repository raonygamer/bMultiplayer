#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/ActionWindow.hpp>
#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Flight.hpp>
#include <multiplayer/campaign/Launch.hpp>

#include <foundry/black/ProjectilePool.hpp>

namespace multiplayer::campaign
{
    class Combat;
    class Armory;

    /// Records launches on their owner and plays them through the native pool on the other machines.
    class MULTIPLAYER_API Projectiles
    {
    public:
        /// @param service Current session.
        /// @param channel Reliable world operations.
        /// @param population AI ownership.
        /// @param combat Reuses the same positional gunfire as primary shots.
        Projectiles(API& service, Events& channel, Actors& population, Combat& combat);

        /// @param hooks Registration group owned by bFoundry.
        /// @return Whether the launch functions resolved.
        bool Install(foundry::HookGroup& hooks);

        /// @param local Sample to advertise impact support and identify mission changes.
        void Prepare(Player& local);

        /// @param event Host result for a launch in this mission.
        void Confirm(const Event& event);

        /// @param event Received projectile record.
        /// @param local Current campaign sample.
        /// @param supplies Authoritative inventory on the host.
        /// @param now Monotonic server time in milliseconds.
        /// @return Whether to forward an accepted guest launch.
        bool Apply(const Event& event, const Player& local, Armory& supplies, std::uint64_t now);

        /// @param slot Guest represented by the victim's squad actor.
        /// @param side BLACK's source classification.
        /// @param owner Original thrower or Unassigned for an unowned blast.
        /// @param current Whether that thrower still belongs to this mission attempt.
        /// @param friendly Whether this room allows team damage.
        /// @return Whether to include this contribution before the native shock waves merge.
        static bool HitsGuest(std::uint8_t slot, unsigned side, std::uint8_t owner, bool current, bool friendly) noexcept;

        /// @param victim Character whose queued explosion is taking effect.
        /// @return The issuing guest, if they are still in this attempt.
        std::uint8_t GetThrower(const black::Character& victim) const noexcept;

    private:
        /// A native pool entry can outlive a participant or a mission attempt.
        struct Owner
        {
            std::uint32_t Participant = 0;  ///< Identity independent of the lobby slot.
            std::uint8_t Slot = Unassigned; ///< Sender of the accepted shot.
            std::uint8_t Load = 0;          ///< Shooter's mission generation.
            bool Hostile = false;           ///< Distinguish enemy ordnance from neutral scenery.
        };

        /// Both allocations and retirement use the native slot index.
        struct Entry
        {
            Owner Shooter; ///< Participant credited for delayed damage.
            Flight Path;   ///< Local and host results for the current allocation.
        };

        /// @param pool Native shared allocator.
        /// @param projectile Object in that allocator.
        /// @param rocket Select the rocket or grenade pool.
        /// @return Matching slot, if it belongs to the active pool.
        Entry* Find(foundry::GPointer<black::ProjectilePool> pool, foundry::GPointer<black::Projectile> projectile, bool rocket) noexcept;

        /// @tparam Remove Native detonation or retirement callback.
        /// @param pool Native shared allocator.
        /// @param projectile Object being removed by BLACK.
        /// @param rocket Select the rocket or grenade pool.
        /// @param detonate Schedule a blast.
        /// @param effect Native effect selector for a rocket.
        /// @param remove Call BLACK with the reconciled flags under the shot's original owner.
        template <typename Remove>
        void Retire(foundry::GPointer<black::ProjectilePool> pool, foundry::GPointer<black::Projectile> projectile, bool rocket, unsigned detonate, unsigned effect, Remove remove);

        /// @param projectile Projectile being updated.
        /// @param delta Simulation time for this update.
        /// @param rocket Select the rocket or grenade pool.
        /// @return Whether BLACK should run its normal trajectory code.
        bool Advance(foundry::GPointer<black::Projectile> projectile, float delta, bool rocket);

        /// @param path Launch associated with the current allocation.
        /// @param projectile Object being retired.
        /// @param rocket Select the rocket or grenade pool.
        /// @param detonate Native blast flag, corrected to match the host.
        /// @param effect Native effect selector, corrected to match the host.
        /// @return Whether to retire the object on this frame.
        bool Resolve(Flight& path, black::Projectile& projectile, bool rocket, unsigned& detonate, unsigned& effect);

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

        std::array<ActionWindow, Capacity> windows = {};                                               ///< One clock per connection, retained through guest retries.
        API& network;                                                                                  ///< Participant snapshots.
        Events& events;                                                                                ///< Shared reliable order.
        Actors& actors;                                                                                ///< Ownership of local AI.
        Combat& shots;                                                                                 ///< Partner weapon sounds and hearing.
        foundry::GPointer<Arguments> arguments;                                                        ///< One reusable title allocation.
        std::array<Entry, std::tuple_size_v<decltype(black::ProjectilePool::Grenades)>> grenades = {}; ///< Native grenade slots.
        std::array<Entry, std::tuple_size_v<decltype(black::ProjectilePool::Rockets)>> rockets = {};   ///< Native rocket slots.
        std::uint32_t sequence = 0;                                                                    ///< Monotonic local launch number across both pools.
        std::uint32_t participant = 0;                                                                 ///< Owner of the current campaign.
        std::uint8_t load = 0;                                                                         ///< Local mission generation.
        bool rocketUpdates = false;                                                                    ///< Whether the title exposes rocket updates.
        bool grenadeUpdates = false;                                                                   ///< Whether this copy can defer grenade impacts.
        bool grenadeReports = false;                                                                   ///< Host advertises grenade confirmations.
        Owner launching;                                                                               ///< Current guest replay during the native allocation.
        Owner exploding;                                                                               ///< Current projectile while BLACK schedules delayed damage.
        std::array<Owner, std::tuple_size_v<decltype(black::AIManager::Brains)>> blasts = {};          ///< Source of each mission actor's queued blast.
        const Event* replay = nullptr;                                                                 ///< Prevent echoing a remote projectile.
        bool playerRocket = false;                                                                     ///< Override only the AI trajectory of a guest's RPG.
    };
}
