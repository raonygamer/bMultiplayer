#pragma once

#include <multiplayer/API.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/MissionObjects.hpp>

namespace multiplayer::campaign
{
    /// Key of the script object that created a character.
    using Identity = std::array<std::uint32_t, 2>;

    /// Fixed actor sample in BKCO v19 order.
    struct Pose
    {
        Identity Key;                         ///< Spawn key, independent of the local brain index.
        std::uint8_t Life;                    ///< Native life state.
        std::uint8_t Crouch;                  ///< Lower stance.
        std::uint8_t Fire;                    ///< Trigger.
        std::uint8_t Actions;                 ///< Bit zero requests a melee animation.
        Vector Feet;                          ///< World coordinates.
        black::Vector4 Angles;                ///< Body, torso, aim and pitch angles in degrees.
        Vector Movement;                      ///< Locomotion direction.
        float Rate;                           ///< Animation speed.
        float Health;                         ///< Host hit points.
        Vector Aim;                           ///< Aim vector.
        std::array<std::uint8_t, 4> Reaction; ///< Hit animation sequence and parameters.

        /// @return Whether this sample can be used by a native actor.
        bool IsValid() const noexcept;
    };

    static_assert(sizeof(Pose) == 76);

    /// Owns session partners and applies the host's character samples on the title thread.
    class Actors
    {
    public:
        /// @param network Borrowed campaign service.
        explicit Actors(API& network);
        /// Registers controller, animation and targeting callbacks once at startup.
        /// @param hooks Runtime lifetime group.
        /// @return False when required title functions are missing.
        bool Install(foundry::HookGroup& hooks);
        /// @param local Current player sample.
        /// @param now Monotonic time in milliseconds.
        void Update(const Player& local, std::uint64_t now);
        /// @param slot Member slot.
        /// @return A live partner or null during transitions.
        black::Character* Partner(std::uint8_t slot) const noexcept;
        /// @param key Script identity.
        /// @return Current body for the supplied key or null.
        static black::Character* Find(Identity key) noexcept;
        /// @param key Character name.
        /// @return Whether this name is reserved for a partner.
        static bool IsPartner(Identity key) noexcept;
        /// @return True while a guest is following the host's AI.
        bool IsFollowing() const noexcept;

    private:
        /// @param world Ready level.
        /// @param slot Network slot.
        /// @param player Validated sender.
        void Spawn(black::World& world, std::uint8_t slot, const Player& player);
        /// @param world Current level.
        /// @param slot Member slot.
        /// @param player Last peer sample, null on timeout.
        /// @param now Current tick.
        void Track(black::World& world, std::uint8_t slot, const Player* player, std::uint64_t now);
        /// @param brain Actor to drive.
        /// @return Whether this actor's controller was replaced.
        bool Drive(black::AIBrain& brain);
        /// @param body Character to move.
        /// @param feet Authoritative position.
        /// @param yaw Heading in degrees for large displacements.
        /// @param delta Seconds since the last simulation update.
        void Move(black::Character& body, Vector feet, float yaw, float delta);
        /// Sends native AI poses once per network sample.
        void Send();
        /// @param world Current world.
        /// @param now Monotonic receive time.
        void Receive(black::World& world, std::uint64_t now);
        /// @param key Script spawn key.
        /// @return Last valid sample for this identity or null.
        const Pose* Lookup(Identity key) const noexcept;

        /// Per-player state independent of the addresses recycled by BLACK's pool.
        struct PartnerState
        {
            foundry::GPointer<black::Character> Body; ///< Verified against Key before use.
            std::uint64_t Retry = 0;                  ///< Next spawn attempt.
            std::uint8_t Weapon = 0;                  ///< Last model selected.
        };

        API& network;                                               ///< Title-thread session.
        std::array<foundry::GPointer<void>, Capacity> placements{}; ///< Title-owned placement blocks retained across missions.
        std::array<PartnerState, Capacity> partners{};              ///< Slot to living character mapping.
        std::array<Pose, 15> poses{};                               ///< Most recent complete set.
        std::size_t count = 0;                                      ///< Populated entries.
        std::uint64_t lastReceived = 0;                             ///< Staleness deadline origin.
        std::uint64_t nextSend = 0;                                 ///< AI sample cadence.
        std::uint8_t load = 0;                                      ///< Local mission incarnation.
        foundry::GPointer<black::Vector4> target;                   ///< Reused aligned title vector.
        bool active = false;                                        ///< Between world setup and teardown.
    };
}
