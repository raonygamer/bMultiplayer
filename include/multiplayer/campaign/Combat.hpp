#pragma once

#include <multiplayer/Export.hpp>

#include <foundry/black/SceneEffects.hpp>
#include <foundry/black/Weapon.hpp>
#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Armory.hpp>
#include <multiplayer/campaign/Launch.hpp>
#include <multiplayer/campaign/Shot.hpp>

namespace multiplayer::campaign
{
    /// The server fires guest weapons from their own native controllers and publishes accepted rays.
    class MULTIPLAYER_API Combat
    {
    public:
        /// @param service Session owned by this mod.
        /// @param characters Partner identities used for attribution.
        /// @param supplies Host's equipment records for guest fire.
        Combat(API& service, Actors& characters, Armory& supplies);
        /// @param hooks Permanent hook group.
        /// @return False if the retail bullet path is unavailable.
        bool Install(foundry::HookGroup& hooks);
        /// @param sample Latest local state.
        void Update(const Player& sample);

        /// Play an accepted partner launch through the actor's positional voice.
        /// @param slot Firing partner.
        /// @param kind Native launch path.
        /// @param position Aligned launch position retained in title memory.
        void ReportLaunch(std::uint8_t slot, Launch::Kind kind, foundry::GPointer<const black::Vector4> position);

        /// @return Partner whose bullets are being simulated, otherwise Unassigned.
        std::uint8_t GetShooter() const noexcept
        {
            return source;
        }

    private:
        /// Weapon storage retained until the corresponding pellet lands.
        struct Source
        {
            black::WeaponInstance Weapon; ///< Partner-owned weapon retained through impact.
            black::FireMode Fire;         ///< Native pellet configuration.
        };

        /// Stable aligned title memory, never shared with the local ammunition pool.
        struct Replay
        {
            black::BulletPool Pool;         ///< Travelling pellets.
            black::Vector4 Origin;          ///< Aligned spawn position.
            black::Vector4 Direction;       ///< Aligned ray.
            black::Vector4 End;             ///< First impact or end of range.
            black::EffectSource Muzzle;     ///< Aligned frame for this partner's world effect.
            std::array<Source, 16> Sources; ///< One per live slot.
        };

        static_assert(offsetof(Replay, Origin) % 16 == 0 && offsetof(Replay, Muzzle) % 16 == 0);

        /// The character owns its voice and BLACK updates it. No extra voices are taken from the level.
        struct Binding
        {
            foundry::GPointer<black::WeaponSound> Sound; ///< Current primary weapon's voice.
            std::uint64_t Name = 0;                      ///< Last requested weapon.
            std::uint32_t Definition = 0;                ///< Detect native reuse even at the same address.
        };

        /// @param slot Firing peer.
        /// @param shot Validated trigger event.
        /// @param entry Local definition matched by name.
        /// @param block Reusable replay storage, including the aligned shot origin.
        void Announce(std::uint8_t slot, const Shot& shot, const black::WeaponDefinition& entry, Replay& block);

        /// @param partner Validated partner body.
        /// @param id Zero-based weapon number used by enemy hearing.
        /// @param entry Matching local weapon definition.
        /// @param suppressed Whether this shot used a suppressor.
        /// @param position Weapon position in title memory.
        void Report(black::Character& partner, std::uint32_t id, const black::WeaponDefinition& entry, bool suppressed, foundry::GPointer<const black::Vector4> position);

        /// @param block Current shot coordinates.
        /// @param reach Native distance to the first impact.
        static void Trace(Replay& block, float reach);

        /// Replays belong to an individual participant in one load, even when a slot is reassigned.
        struct Shooter
        {
            foundry::GPointer<Replay> Block = {}; ///< Lazily allocated once for this slot.
            std::uint64_t LastShot = 0;           ///< Last primary shot on the simulation clock.
            std::uint64_t Burst = 0;              ///< First shot in this burst.
            std::uint8_t Weapon = 0;              ///< One-based definition of the last trigger pull.
            FireCadence Cadence;                  ///< Uses the server clock even across weapon changes.
            Binding Voice = {};                   ///< Current partner weapon binding.
            std::uint32_t Participant = 0;        ///< Session identity or zero when vacant.
            std::uint8_t Load = 0;                ///< Shooter's mission epoch.

            /// Drops in-flight shots and borrowed sound state on departure or reload.
            void Reset();
        };

        /// Drains shots and advances live pellets once per native simulation step.
        void Advance();

        /// @param slot Shooter.
        /// @param shot Validated trigger pull.
        /// @param world Live native world.
        void Fire(std::uint8_t slot, const Shot& shot, black::World& world);
        /// @param slot Originating member.
        /// @param world Live native world.
        void Step(std::uint8_t slot, black::World& world);
        /// @param slot Admitted guest.
        /// @param world Server simulation at the current bullet step.
        void Trigger(std::uint8_t slot, black::World& world);

        /// @param shot Captured host trigger or server-generated shot.
        void Send(Shot& shot);
        /// @param local Current simulation sample.
        /// @param world Resident campaign world.
        /// @param room Admitted participants.
        void Receive(const Player& local, black::World& world, const Room& room);

        API& network;                                ///< Borrowed title-thread session.
        Actors& actors;                              ///< Native body ownership.
        Armory& armory;                              ///< Shared balances for shots and world transfers.
        std::array<Shooter, Capacity> shooters = {}; ///< Reusable state for remote shooters.
        Shot pending{};                              ///< Pellets captured during a local fire call.
        std::minstd_rand spread;                     ///< Only the server draws dispersion offsets.
        std::uint8_t load = 0;                       ///< Local mission epoch.
        std::uint8_t source = Unassigned;            ///< Shooter while stepping a remote projectile.
        bool enabled = false;                        ///< Active only with other peers in a mission.
        bool capturing = false;                      ///< Inside local primary fire.
    };
}
