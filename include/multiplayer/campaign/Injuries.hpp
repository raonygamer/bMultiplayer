#pragma once

#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Health.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Game.hpp>

namespace multiplayer::campaign
{
    class Actors;
    class Combat;

    /// Authoritative damage and treatment for players represented by squad actors.
    class MULTIPLAYER_API Injuries
    {
    public:
        /// @param service Current room.
        /// @param channel Reliable campaign events.
        /// @param supplies Authoritative pouch contents.
        /// @param characters Native party actors.
        /// @param shots Current projectile replay source.
        Injuries(API& service, Events& channel, Armory& supplies, Actors& characters, const Combat& shots) noexcept;

        /// @param hooks Hook group retained throughout the mod lifetime.
        /// @return Whether the native character and first aid paths matched.
        bool Install(foundry::HookGroup& hooks);
        /// @param local Current simulation attempt.
        void Update(const Player& local);
        /// @param slot Victim of an accepted hit in the server simulation.
        /// @param power Final damage computed by BLACK after room rules.
        void Hurt(std::uint8_t slot, float power);
        /// @param slot Admitted guest asking for first aid.
        /// @return Whether this participant is alive and below full health.
        bool Injured(std::uint8_t slot) const noexcept;
        /// @param slot Recipient of an immediate-use kit committed by the pickup authority.
        /// @return Whether the pickup changed the player's health.
        bool FirstAid(std::uint8_t slot);
        /// Applies the server's defeat before processing inventory grants, even when the event stream stalls.
        /// @param local Current guest body sample, marked down immediately.
        void Defeat(Player& local) const;
        /// @param event Confirmed health after a server hit or treatment.
        /// @param world Resident mission.
        void Receive(const Event& event, black::World& world);

    private:
        /// @param slot Victim on this server.
        /// @param shooter Character supplying the hit.
        /// @param power Native falloff-adjusted damage.
        void Bullet(std::uint8_t slot, const black::Character& shooter, float power);
        /// @param slot Guest to notify of their changed health.
        void Flush(std::uint8_t slot);

        /// Coalesce simultaneous hits and retain the totals under backpressure.
        struct Patient
        {
            Health Points = {};           ///< Current server balance.
            std::uint32_t Owner = 0;      ///< Persistent server record.
            std::uint32_t Connection = 0; ///< Current route incarnation for private receipts.
            float Damage = 0;             ///< Points since the last queued update.
            bool Pending = false;         ///< A correction or hit is outstanding.
        };

        API& network;                                     ///< Current session.
        Events& events;                                   ///< Ordered campaign stream.
        Armory& armory;                                   ///< Equipment consumed on treatment.
        Actors& actors;                                   ///< Player representations in the simulation.
        const Combat& combat;                             ///< Replay attribution.
        std::array<Patient, Member::Limit> patients = {}; ///< No entry for the server anchor.
        std::uint32_t server = 0;                         ///< Server identity at initialization.
        std::uint8_t load = 0;                            ///< Attempt discriminator.
    };
}
