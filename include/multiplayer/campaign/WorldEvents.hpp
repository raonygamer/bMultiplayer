#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Damage.hpp>
#include <multiplayer/campaign/Injuries.hpp>
#include <multiplayer/campaign/Objectives.hpp>
#include <multiplayer/campaign/Outcome.hpp>
#include <multiplayer/campaign/Projectiles.hpp>
#include <multiplayer/campaign/Scenery.hpp>
#include <multiplayer/campaign/Scorecard.hpp>
#include <multiplayer/campaign/Sightline.hpp>
#include <multiplayer/campaign/WorldItems.hpp>

namespace multiplayer::campaign
{
    /// Coordinates ordered campaign operations after a joining guest restores the baseline.
    class MULTIPLAYER_API WorldEvents
    {
    public:
        /// @param service Active session.
        /// @param characters Actor ownership and lookup.
        /// @param shots Partner weapon reports and attribution of incoming bullets.
        /// @param rules Settings shared by the host.
        /// @param supplies Per-player equipment and ammunition.
        WorldEvents(API& service, Actors& characters, Combat& shots, const RoomSettings& rules, Armory& supplies);
        /// @param hooks Hooks held until shutdown.
        /// @return False when death handling is unavailable.
        bool Install(foundry::HookGroup& hooks);
        /// @param local Local sample to publish with its catch-up phase.
        void Prepare(Player& local);
        /// @param local Latest local sample.
        /// @param now Monotonic milliseconds.
        /// @param allowView Whether menus have left the spectator in control.
        void Update(const Player& local, std::uint64_t now, bool allowView);

        /// A server placement ends a guest's outstanding request to leave the previous area.
        void Placed();

        /// @return Server gate tracking for landings that skip a volume.
        Travel& GetTravel() noexcept
        {
            return travel;
        }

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

        /// @return The sealed campaign result for the native results screen.
        const Scorecard& GetScores() const noexcept
        {
            return scores;
        }

        /// @return Server damage accounting for the active squad.
        Injuries& GetInjuries() noexcept
        {
            return injuries;
        }

        /// @return Physical inventory and item transfers in the current world.
        WorldItems& GetItems() noexcept
        {
            return items;
        }

    private:
        API& network;            ///< Reliable event transport.
        Armory& armory;          ///< Server balances for launch validation.
        Sightline sight;         ///< Shared, sequential cover checks on the simulation thread.
        Events events;           ///< Campaign event channel.
        Injuries injuries;       ///< Confirmed hits and player health.
        Projectiles projectiles; ///< Native grenades and rockets.
        Scorecard scores;        ///< Player totals for this mission.
        Damage damage;           ///< Host decisions for AI casualties.
        Travel travel;           ///< Party movement across streamed areas.
        Life life;               ///< Team recovery.
        Outcome outcome;         ///< Mission outcome and retry.
        Scenery scenery;         ///< Persistent changes to world geometry.
        WorldItems items;        ///< Physical equipment independent of shared objectives.
        Objectives objectives;   ///< Mission progress.
    };
}
