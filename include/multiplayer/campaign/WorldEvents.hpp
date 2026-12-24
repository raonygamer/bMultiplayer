#pragma once

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Objectives.hpp>
#include <multiplayer/campaign/Outcome.hpp>

namespace multiplayer::campaign
{
    /// Applies each authoritative death once through BLACK's normal death handler.
    class WorldEvents
    {
    public:
        /// @param service Active session.
        /// @param characters Actor ownership and lookup.
        WorldEvents(API& service, Actors& characters);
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
        /// @param shooter Source of the fatal hit.
        /// @param key Name of the victim's spawn.
        /// @param noise Native noise class.
        /// @param part Hit part.
        /// @param direction Incoming ray.
        /// @param damage Fatal hit.
        void Send(black::Character* shooter, Identity key, unsigned noise, unsigned part, const black::Vector4& direction, float damage);
        /// @param record Validated host world event.
        /// @param world Live mission.
        void Apply(Bytes record, black::World& world);

        API& network;                          ///< Reliable event transport.
        Actors& actors;                        ///< Character ownership.
        Events events;                         ///< Campaign event channel.
        Life life;                             ///< Team recovery.
        Outcome outcome;                       ///< Mission outcome and retry.
        Objectives objectives;                 ///< Mission progress.
        foundry::GPointer<black::Vector4> ray; ///< Reusable aligned title argument.
        bool applying = false;                 ///< Reentry guard during native death playback.
    };
}
