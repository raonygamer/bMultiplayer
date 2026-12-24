#pragma once

#include <foundry/black/SceneEffects.hpp>
#include <foundry/black/Weapon.hpp>
#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Shot.hpp>

namespace multiplayer::campaign
{
    /// Captures native shots and simulates partner bullets in a separate fixed pool per shooter.
    class Combat
    {
    public:
        /// @param service Session owned by this mod.
        /// @param characters Partner identities used for attribution.
        Combat(API& service, Actors& characters);
        /// @param hooks Permanent hook group.
        /// @return False if the retail bullet path is unavailable.
        bool Install(foundry::HookGroup& hooks);
        /// @param sample Latest local state.
        /// @param now Current time in milliseconds.
        void Update(const Player& sample, std::uint64_t now);

    private:
        /// Weapon storage retained until the corresponding pellet lands.
        struct Source
        {
            black::WeaponInstance Weapon; ///< Local player damage semantics.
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

        /// @param block Current shot coordinates.
        /// @param reach Native distance to the first impact.
        static void Trace(Replay& block, float reach);

        std::array<Binding, Capacity> voices = {}; ///< Bind only when the model or weapon changes.

        /// @param slot Shooter.
        /// @param shot Validated trigger pull.
        /// @param world Live native world.
        void Fire(std::uint8_t slot, const Shot& shot, black::World& world);
        /// @param slot Originating member.
        /// @param world Live native world.
        void Step(std::uint8_t slot, black::World& world);
        /// Forwards the current pull to members of this level.
        void Send();

        API& network;                                            ///< Borrowed title-thread session.
        Actors& actors;                                          ///< Native body ownership.
        std::array<foundry::GPointer<Replay>, Capacity> pools{}; ///< Lazily allocated for each remote shooter.
        std::array<std::uint8_t, Capacity> epochs{};             ///< Detect remote restarts.
        Shot pending{};                                          ///< Pellets captured during a local fire call.
        std::uint32_t clock = 0;                                 ///< Timestamp of the current frame.
        std::uint8_t load = 0;                                   ///< Local mission epoch.
        std::uint8_t source = Unassigned;                        ///< Shooter while stepping a remote projectile.
        bool enabled = false;                                    ///< Active only with other peers in a mission.
        bool capturing = false;                                  ///< Inside local primary fire.
    };
}
