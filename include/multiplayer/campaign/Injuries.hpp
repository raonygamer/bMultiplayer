#pragma once

#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/campaign/Health.hpp>
#include <multiplayer/campaign/Treatment.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/Weapon.hpp>

namespace multiplayer::campaign
{
    class Actors;
    class Combat;
    class RoomSettings;

    /// Authoritative damage and treatment for players represented by squad actors.
    class MULTIPLAYER_API Injuries
    {
    public:
        /// @param service Current room.
        /// @param supplies Authoritative pouch contents.
        /// @param characters Native party actors.
        /// @param shots Current projectile replay source.
        /// @param channel Reliable private damage reactions.
        /// @param rules Host policy for recovery after a fall.
        Injuries(API& service, Armory& supplies, Actors& characters, const Combat& shots, Events& channel, const RoomSettings& rules) noexcept;
        /// Release the aligned reaction buffer in title memory.
        ~Injuries();

        /// @param hooks Hook group retained throughout the mod lifetime.
        /// @return Whether the native character and first aid paths matched.
        bool Install(foundry::HookGroup& hooks);
        /// @param local Current simulation attempt.
        void Update(const Player& local);
        /// @param slot Victim of an accepted hit in the server simulation.
        /// @param power Final damage computed by BLACK after room rules.
        /// @param origin Source of the confirmed damage for the victim's directional display.
        void Hurt(std::uint8_t slot, float power, const black::Vector4* origin = nullptr);
        /// @param event Private reaction to an accepted hit.
        /// @param player First-person controller on the receiving machine.
        void React(const Event& event, black::Character& player);
        /// @param slot Admitted guest asking for first aid.
        /// @return Whether this participant is alive and below full health.
        bool Injured(std::uint8_t slot) const noexcept;
        /// @param slot Admitted guest reserving a carried kit.
        /// @return Whether BLACK admits the kit into the server's pouch.
        bool CanCarryKit(std::uint8_t slot);
        /// @param slot Recipient of an immediate-use kit committed by the pickup authority.
        /// @return Whether the pickup changed the player's health.
        bool FirstAid(std::uint8_t slot);

    private:
        /// @param hooks Lifetime group for BLACK's player handler.
        /// @return True if the full calculation and presentation paths are available.
        bool InstallHits(foundry::HookGroup& hooks);

        /// @param slot Victim on this server.
        /// @param target Character hit by the native trace.
        /// @param hit Arguments from the title's immediate or delayed bullet dispatcher.
        void Bullet(std::uint8_t slot, const black::Character& target, const black::BulletHit& hit);

        /// The two synchronous calls to the player handler have disjoint effects.
        struct HitCall
        {
            std::uint32_t Player = 0; ///< Authoritative player record during the server calculation.
            std::uint32_t Origin = 0; ///< Aligned source position during a confirmed local reaction.
            float Power = 0;          ///< Zero for a blank, otherwise the final health debit.
        };

        /// Health belongs to a room member across disconnections. Only their current route can consume it.
        struct Patient
        {
            black::Vector3 Origin = {};   ///< Last impact source on this frame.
            float Power = 0;              ///< Combined reaction strength pending delivery.
            Health Points = {};           ///< Current server balance.
            std::uint32_t Owner = 0;      ///< Persistent server record.
            std::uint32_t Connection = 0; ///< Current route incarnation for private receipts.
        };

        /// @param slot Current connection to the local server.
        /// @return The participant on this connection, or null while changing seats.
        const Patient* FindPatient(std::uint8_t slot) const noexcept;

        API& network;                                     ///< Current session.
        Armory& armory;                                   ///< Equipment consumed on treatment.
        Actors& actors;                                   ///< Player representations in the simulation.
        const Combat& combat;                             ///< Replay attribution.
        Events& events;                                   ///< Private reactions sent only to the victim.
        const RoomSettings& settings;                     ///< Current server recovery rules.
        HitCall* call = nullptr;                          ///< Borrowed for the duration of a nested title call.
        foundry::GPointer<void> reaction;                 ///< Aligned scratch vectors shared by successive local reactions.
        Treatment treatment;                              ///< Runs the same player kit code used by the host.
        std::array<Patient, Member::Limit> patients = {}; ///< No entry for the server anchor.
        std::uint32_t server = 0;                         ///< Server identity at initialization.
        std::uint8_t load = 0;                            ///< Attempt discriminator.
    };
}
