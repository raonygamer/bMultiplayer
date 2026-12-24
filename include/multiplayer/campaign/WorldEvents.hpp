#pragma once

#include <multiplayer/campaign/Damage.hpp>
#include <multiplayer/campaign/Objectives.hpp>
#include <multiplayer/campaign/Outcome.hpp>
#include <multiplayer/campaign/Projectiles.hpp>
#include <multiplayer/campaign/Scenery.hpp>

namespace multiplayer::campaign
{
    /// Coordinates ordered campaign operations after a joining guest restores the baseline.
    class WorldEvents
    {
    public:
        /// @param service Active session.
        /// @param characters Actor ownership and lookup.
        /// @param shots Ownership of incoming bullets during native damage calls.
        WorldEvents(API& service, Actors& characters, const Combat& shots);
        /// @param hooks Hooks held until shutdown.
        /// @return False when death handling is unavailable.
        bool Install(foundry::HookGroup& hooks);
        /// @param local Local sample to publish with its catch-up phase.
        void Prepare(Player& local);
        /// @param local Latest local sample.
        /// @param now Monotonic milliseconds.
        void Update(const Player& local, std::uint64_t now);

        /// @return Team recovery service for the pause menu.
        Life& GetLife() noexcept
        {
            return life;
        }

        /// @return Camera and revive state for the campaign HUD.
        const Life& GetLife() const noexcept
        {
            return life;
        }

    private:
        API& network;            ///< Reliable event transport.
        Events events;           ///< Campaign event channel.
        Damage damage;           ///< Host decisions for AI casualties.
        Travel travel;           ///< Party movement across streamed areas.
        Life life;               ///< Team recovery.
        Outcome outcome;         ///< Mission outcome and retry.
        Projectiles projectiles; ///< Native grenades and rockets.
        Scenery scenery;         ///< Persistent changes to world geometry.
        Objectives objectives;   ///< Mission progress.
    };
}
