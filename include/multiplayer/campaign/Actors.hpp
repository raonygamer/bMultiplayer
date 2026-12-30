#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>
#include <multiplayer/Partner.hpp>
#include <multiplayer/campaign/ArmPose.hpp>
#include <multiplayer/campaign/Grip.hpp>
#include <multiplayer/campaign/LegTrack.hpp>
#include <multiplayer/campaign/Loadouts.hpp>
#include <multiplayer/campaign/Magazine.hpp>
#include <multiplayer/campaign/PartnerPool.hpp>
#include <multiplayer/campaign/PlayerTrack.hpp>
#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/campaign/SoldierMotion.hpp>
#include <multiplayer/campaign/WaveSchedule.hpp>
#include <multiplayer/campaign/WeaponFoley.hpp>
#include <multiplayer/campaign/WeaponLibrary.hpp>
#include <multiplayer/campaign/WeaponModel.hpp>
#include <multiplayer/campaign/WeaponParts.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/MissionObjects.hpp>
#include <foundry/black/Muzzle.hpp>
#include <foundry/black/Physics.hpp>
#include <foundry/fixes/LedgeClimb.hpp>

#include <bitset>

namespace multiplayer::campaign
{
    class Life;

    /// The most recent hit on this actor. Repeated snapshots do not restart the animation.
    struct Reaction
    {
        std::uint8_t Sequence; ///< Advances on each new hit, wrapping at 256.
        std::uint8_t Clip;     ///< Native reaction kind.
        std::uint8_t Part;     ///< Struck body region.
        std::uint8_t Flags;    ///< Back hit in bit zero, generation in bits one through five, shield in bits six and seven.

        /// @return Which occupant of a reusable spawn this reaction describes.
        std::uint8_t Generation() const noexcept
        {
            return (Flags >> 1) & 31;
        }

        /// @param mount Native shield mount of the current occupant, if any.
        /// @note Record the persistent damage stage even if the hit animation itself was lost.
        void CaptureShield(const black::CharacterAttachments* mount) noexcept
        {
            Flags &= 0x3F;
            if (mount && mount->ModelCount == 3)
            {
                const auto stage = mount->GetModel() ? mount->Selected : 3;
                Flags |= static_cast<std::uint8_t>(stage << 6);
            }
        }

        /// @param mount The same soldier's local shield. BLACK initializes all variants on a new spawn.
        void ApplyShield(black::CharacterAttachments* mount) const noexcept
        {
            if (!mount || mount->ModelCount != 3)
                return;
            const auto stage = static_cast<std::uint8_t>(Flags >> 6);
            if (stage == 3)
            {
                // 0x1E7675 selects the last stage before 0x1E5DC5 detaches it.
                mount->Selected = 2;
                mount->Alternates.back() = nullptr;
            }
            else
                mount->Selected = stage;
        }
    };

    /// Fixed actor sample in campaign wire order.
    struct MULTIPLAYER_API Pose
    {
        Identity Key;                  ///< Spawn key, independent of the local brain index.
        std::uint8_t Life;             ///< Native life state.
        std::uint8_t Crouch;           ///< Lower stance.
        std::uint8_t Fire;             ///< Trigger.
        std::uint8_t Actions;          ///< Melee in bit zero and the primary magazine in bits one through seven.
        Vector Feet;                   ///< World coordinates.
        black::Vector4 Angles;         ///< Body, torso, aim and pitch angles in degrees.
        std::array<float, 2> Movement; ///< Horizontal direction. The native controller always sets Y to zero.
        float Rate;                    ///< Animation speed.
        float Health;                  ///< Host hit points.
        Vector Aim;                    ///< Aim vector.
        Reaction Hit;                  ///< Hit animation sequence and parameters.

        /// @return Whether this sample can be used by a native actor.
        bool IsValid() const noexcept;
    };

    static_assert(offsetof(Pose, Hit) == 68 && sizeof(Pose) == protocol::NPCSize);
    static_assert(std::tuple_size_v<decltype(black::AIManager::Brains)> == protocol::NPCCount);

    /// Owns session partners and applies the host's character samples on the title thread.
    class MULTIPLAYER_API Actors
    {
    public:
        /// @param network Borrowed campaign service.
        /// @param settings Rules received before processing the title frame.
        Actors(API& network, const RoomSettings& settings);
        /// Releases the shared position argument after the last update.
        ~Actors();

        /// @return Whether partner attacks may injure the local player.
        bool FriendlyFire() const noexcept
        {
            return active && settings.Get() && settings.Get()->FriendlyFire;
        }

        /// @return Strength of enemy attacks, including while the host plays alone.
        float EnemyDamage() const noexcept
        {
            return settings.Get() ? ServerRules::Scale(settings.Get()->EnemyDamage) : 1.f;
        }

        /// @param body Character whose role is being checked.
        /// @return Whether the native enemy is independent of the connected squad.
        static bool IsEnemy(const black::Character& body) noexcept;
        /// @param objects Both resident script tables.
        /// @param key Actor or reinforcement identity.
        /// @return The native spawn to use, or null while its unit is absent.
        static foundry::GPointer<black::CharacterSpawn> FindSpawn(const black::MissionObjects& objects, Identity key);
        /// Registers controller, animation and targeting callbacks once at startup.
        /// @param hooks Runtime lifetime group.
        /// @param life Spectator target for drawing partners.
        /// @return False when required title functions are missing.
        bool Install(foundry::HookGroup& hooks, const Life& life);
        /// @param local Current player sample.
        /// @param now Monotonic time in milliseconds.
        /// @param sample Capture the host's AI in the same frame as the player pose.
        void Update(const Player& local, std::uint64_t now, bool sample);
        /// @param key Script spawn shared by successive characters.
        /// @return Host generation of its current occupant, or the guest's most recent observation.
        std::uint8_t Generation(Identity key) const noexcept;
        /// @param key Spawn whose current character died on the host.
        /// @return Generation to include in the death record.
        std::uint8_t ConfirmDeath(Identity key) noexcept;
        /// @param key Confirmed victim.
        /// @param generation Host generation of the victim.
        /// @return False when the guest has already seen a replacement.
        bool Retire(Identity key, std::uint8_t generation) noexcept;
        /// @param slot Member slot.
        /// @return A live partner or null during transitions.
        black::Character* Partner(std::uint8_t slot) const noexcept;
        /// @param slot Teammate with a live model in this unit.
        /// @param position World point just above the helmet. Unchanged if the skeleton is unavailable.
        /// @return Whether the point came from the current soldier pose.
        bool Helmet(std::uint8_t slot, Vector& position) const noexcept;
        /// @param slot Teammate whose rendered camera is needed on the title thread.
        /// @return Interpolated body and aim until the next update, or null before a living body exists.
        const PlayerFrame* Presentation(std::uint8_t slot) const noexcept;
        /// @param slot Guest seat active on the server.
        /// @return Body after applying the latest server placement, null during a handoff.
        const black::Character* Simulated(std::uint8_t slot) const noexcept;
        /// @param key Script identity.
        /// @return Current body for the supplied key or null.
        static black::Character* Find(Identity key) noexcept;
        /// @return True while a guest is following the host's AI.
        bool IsFollowing() const noexcept;

        /// @return Whether the host's actor stream has been silent for at least a second.
        bool IsWaiting() const noexcept
        {
            return suspended && lastUpdate - lastReceived >= 1000 && IsFollowing();
        }

        /// @param slot Confirmed remote shooter.
        /// @param id Zero-based weapon ID in the server's shot record.
        void PartnerShot(std::uint8_t slot, std::uint8_t id) noexcept;

        /// @param body Actual shooter in the current world.
        /// @param time Simulation time of the discharge.
        /// @param interval Current fire mode's interval in seconds.
        void Discharge(const black::Character& body, float time, float interval);

        /// @param body Native victim of a hit.
        /// @return True for a partner or an AI whose damage belongs to the host.
        bool IsRemote(const black::Character& body) const noexcept;

        /// @return Authored actions shared by the animation and server equipment systems.
        const WeaponLibrary& GetWeaponLibrary() const noexcept
        {
            return library;
        }

    private:
        /// @param hooks Permanent lifetime group.
        /// @return Whether script activation, countdown and spawn accounting are all available.
        bool InstallWaves(foundry::HookGroup& hooks);
        /// @param hooks Permanent sensing and target scoring callbacks.
        /// @return Whether the movement action handles a lost target.
        bool InstallPerception(foundry::HookGroup& hooks);
        /// @param body Candidate in the AI manager's squad.
        /// @param world Current mission.
        /// @param room Authoritative seats and server type.
        /// @return Whether a player body can be targeted, leaving story characters to BLACK.
        bool CanTarget(const black::Character& body, const black::World& world, const Room& room) const noexcept;
        /// @param world Resident mission with the local character still in its target slot.
        /// @param room Authoritative seats and server type.
        void ForgetFallen(const black::World& world, const Room& room) const;
        /// @param id Native target ID used by an observing enemy.
        /// @param world Current mission.
        /// @param room Authoritative seats and server type.
        /// @return A live player in this room, excluding the dedicated streaming anchor.
        const black::Character* TargetPlayer(std::int32_t id, const black::World& world, const Room& room) const noexcept;
        /// @param brain Enemy that completed a native sight test.
        /// @param seen Bit mask of candidate IDs that passed the full visibility check.
        /// @param room Authoritative human membership.
        void RememberPlayers(black::AIBrain& brain, std::uint32_t seen, const Room& room) const;
        /// @param world Resident mission.
        void Reinforce(black::World& world);
        /// Choose a clear authored position for a scheduled extra.
        /// @param world Resident mission.
        /// @param pool Native actors that can occupy an entrance.
        /// @param objects Script objects from the loaded units.
        /// @param entry Reservation being filled.
        /// @param point Original mission entrance.
        /// @return The original or a cleared neighbouring entrance in this attack, or null to wait.
        const black::CharacterSpawn* Entrance(const black::World& world, const black::CharacterPool& pool, const black::MissionObjects& objects, const WaveSchedule::Entry& entry, const black::CharacterSpawn& point);

        /// @param point Verified, resident enemy template.
        /// @param key Unique network identity for this extra actor.
        /// @param placement Initial feet and heading, or null at the original entrance.
        /// @return Whether a new, independent enemy was created.
        bool Recruit(const black::CharacterSpawn& point, Identity key, const black::Vector4* placement);
        /// @param world Resident mission.
        /// @param pool Character allocator.
        /// @param point Source recovered from the current mission object lists.
        /// @return Whether its models and attributes are safe to use.
        static bool Resident(const black::World& world, const black::CharacterPool& pool, const black::CharacterSpawn& point);
        /// @param pool Active character table.
        /// @param incoming Body currently under construction, if any.
        /// @param staleOnly Keep every living reinforcement still present on the host.
        /// @return Whether an extra relinquished a slot to the native campaign.
        bool YieldReinforcement(black::CharacterPool& pool, const black::Character* incoming = nullptr, bool staleOnly = false);

        /// @param hooks Lifetime of the campaign hooks.
        /// @return False if the pool and enemy scan instructions do not match.
        bool InstallPool(foundry::HookGroup& hooks);
        /// Guards delayed formation actions when a partner is removed.
        /// @param hooks Campaign lifetime registrations.
        /// @return True after resolving the native formation calculation.
        bool InstallFormation(foundry::HookGroup& hooks);
        /// Installs the third-person partner draw filter.
        /// @param hooks Title lifetime registrations.
        /// @param life Spectator target for this session.
        void InstallView(foundry::HookGroup& hooks, const Life& life);

        /// @param local Local player at this network tick.
        /// @param body Current first-person character.
        /// @param room Live membership.
        void SendArms(const Player& local, const black::Character& body, const Room& room) const;
        /// @param rig Current model animator before attachment evaluation.
        /// @param slot Partner or offset NPC index.
        /// @return True for a successfully mapped attachment and skin.
        bool ApplyArms(black::WeaponRig& rig, std::size_t slot);

        /// @param body AI actor with a live controller.
        /// @param index Brain slot.
        void PrepareSoldier(const black::Character& body, std::size_t index);

        /// @param weapon Held model key.
        /// @return Whether the model uses the two-handed pistol grip.
        static bool IsSidearm(std::uint64_t weapon) noexcept;
        /// @param slot Partner slot or mission brain index after the partner slots.
        void PrepareGrip(std::size_t slot);

        /// @param pool Living list from the current mission.
        /// @param incoming Character requesting a behaviour, if already created.
        /// @return True after releasing a remote body to make space for a mission actor.
        bool YieldPartner(black::CharacterPool& pool, const black::Character* incoming = nullptr);
        /// @param world Ready level.
        /// @param slot Network slot.
        /// @param player Validated sender.
        void Spawn(black::World& world, std::uint8_t slot, const Player& player);
        /// @param manager Loaded character controllers.
        /// @return Remaining behaviour slots, independent of the character pool.
        static unsigned FreeBehaviours(const black::AIManager& manager);
        /// @param world Current level.
        /// @param slot Member slot.
        /// @param player Last peer sample, null on timeout.
        /// @param now Current tick.
        void Track(black::World& world, std::uint8_t slot, const Player* player, std::uint64_t now);
        /// @param hosting Whether the server is simulating human partners.
        void PlayerContacts(bool hosting) noexcept;
        /// @param brain Actor to drive.
        /// @return Whether this actor's controller was replaced.
        bool Drive(black::AIBrain& brain);
        bool directional = false; ///< Can drive the directional gait at an independent stride rate.
        /// @return Whether the aligned scratch position is ready for a title call.
        bool PrepareTarget();
        /// @param body Character to move.
        /// @param feet Authoritative position.
        /// @param yaw Heading in degrees for large displacements.
        /// @param weight Fraction of distance to advance. One for an already interpolated player.
        void Move(black::Character& body, Vector feet, float yaw, float weight);
        /// Stops queued motion and attacks while keeping the last authoritative poses.
        /// @param reconciled The latest packet could have added actors while Think is stopped.
        void Suspend(bool reconciled = false);
        /// Hands the guest's characters back to the local AI after a disconnect.
        void Restore();
        /// @param world Ready world with a fresh snapshot.
        /// @param now Monotonic receive time.
        void Reconcile(black::World& world, std::uint64_t now);
        /// Sends native AI poses once per network sample.
        /// @param local Host attempt, level and streaming unit.
        void Send(const Player& local);
        /// @param world Current world.
        /// @param now Monotonic receive time.
        void Receive(black::World& world, std::uint64_t now);
        /// @param key Script spawn key.
        /// @return Last valid sample for this identity or null.
        const Pose* Lookup(Identity key) const noexcept;

        /// Per-player state independent of the addresses recycled by BLACK's pool.
        struct PartnerState
        {
            float Diameter = 0;                       ///< Original collision width to restore before pool reuse.
            float StanceRate = 0;                     ///< Soldier's height change rate before assignment to a human.
            std::uint32_t Participant = 0;            ///< Occupant owning this body.
            std::uint32_t Placement = 0;              ///< Last applied spawn or server placement.
            foundry::GPointer<black::Character> Body; ///< Verified against Key before use.
            std::uint64_t Retry = 0;                  ///< Next spawn attempt.
            std::uint64_t NextModel = 0;              ///< Retry time if the stage model is still unavailable.
            foundry::GPointer<const void> Model;      ///< Last attachment set on this body.
            std::uint8_t Weapon = 0;                  ///< Last requested model.
            std::uint8_t Action = 0;                  ///< Last action presented to the character animator.
            foundry::fixes::LedgeClimb Climb;         ///< Server-side descents of this participant since placement.
            PlayerTrack Movement;                     ///< Time-aligned remote body and viewpoint.
            std::array<LegTrack, 2> Legs;             ///< Independent leg transitions between native gait samples.
            ArmTrack Arms;                            ///< First-person pose timeline.
            CueTrack Cues;                            ///< Per-occupant equipment playhead.
            SupportPath Reach;                        ///< Last rendered path to and from the magazine.
            bool Sidearm = false;                     ///< Weapon model needs the two-handed pistol grip.
        };

        /// @param rig Character submitting its weapon request.
        /// @param request The native controller's result.
        /// @return The animation for a live partner, zero to keep the original.
        std::uint32_t PartnerAction(const black::WeaponRig& rig, const black::AnimationRequest& request) noexcept;

        /// @param state Verified living partner.
        /// @param weapon One-based catalogue number, zero for empty hands.
        /// @param now Monotonic time in milliseconds.
        void Equip(PartnerState& state, std::uint8_t weapon, std::uint64_t now);

        static constexpr unsigned Joints = black::WeaponBones::SoldierJoints; ///< Skeleton shared by BLACK's humanoid models.

        /// Rigid equipment follows the same palette as the submitted skin.
        struct alignas(16) Accessory
        {
            black::WeaponFrame Frame;          ///< Local and world transforms for this socket.
            black::CharacterAttachments Model; ///< Draw descriptor referencing the new frame.
        };

        /// Model-space matrices retained for a queued character draw.
        /// @note The soldier skin's first joint maps to -1. The uploader at
        ///       0x16F474 reads it unconditionally, one matrix before Current.
        ///       Keep that unused entry addressable on both alternating frames.
        struct alignas(16) Palette
        {
            black::MuzzleTransform Unused;                                                               ///< Entry -1 in the skin map.
            std::array<black::MuzzleTransform, Joints> Transforms;                                       ///< Entries 0 through 24.
            WeaponModel::Selection Model;                                                                ///< Close-up receiver selected with this pose.
            WeaponParts::Attachment Split;                                                               ///< Temporary extensions for a moving magazine.
            std::array<Accessory, std::tuple_size_v<decltype(black::Character::Accessories)>> Equipment; ///< Other attached models.
        };

        /// @param body Soldier being submitted, with temporary attachment slots.
        /// @param palette This draw's pose and storage for rigid equipment.
        static void AttachModels(black::Character& body, Palette& palette) noexcept;

        static_assert(offsetof(Palette, Transforms) == sizeof(black::MuzzleTransform));
        std::array<foundry::GPointer<Palette>, Capacity + protocol::NPCCount> palettes = {}; ///< Two render poses per soldier on the title heap.

        std::array<foundry::GPointer<black::MuzzleTransform>, Capacity + protocol::NPCCount> prepared{}; ///< Matching skin buffer for the updated weapon socket.
        WeaponLibrary library;                                                                           ///< Native first-person actions from the mounted game.
        WeaponFoley foley;                                                                               ///< Title-owned positional samples, shared by all partners.
        std::array<WeaponModel, 256> models{};                                                           ///< Shared near models, indexed by weapon definition.
        std::array<WeaponParts, 256> parts{};                                                            ///< Per-weapon stage geometry shared between soldiers.
        std::array<SoldierMotion, protocol::NPCCount> soldiers{};                                        ///< Same time base as the title weapon simulation.
        std::array<Joint, Capacity + protocol::NPCCount> magazines{};                                    ///< Animated magazine transforms at the current weapon sample.
        std::bitset<256> requested = {};                                                                 ///< Weapon resources requested in this mission.

        /// Host animation state indexed by brain slot. Keys change on slot reuse.
        struct Wound
        {
            Identity Key = {}; ///< Native actor being animated.
            Reaction Hit = {}; ///< Most recent reaction.
        };

        /// A death can arrive before or after the last pose of this character.
        struct Casualty
        {
            Identity Key = {};           ///< Retired spawn.
            std::uint8_t Generation = 0; ///< Occupant that died.
        };

        /// @param brain Index of the observed mission brain.
        /// @param key Its current spawn.
        /// @return Reaction state for this life, reset on reassignment.
        Reaction& Observe(unsigned brain, Identity key) noexcept;

        /// State saved while a native brain follows the host.
        struct Control
        {
            Identity Key = {};                        ///< Protects against reuse of a brain by another spawn.
            foundry::GPointer<black::Character> Body; ///< Original character.
            std::uint64_t Missing = 0;                ///< First confirmed absence from a complete snapshot.
            std::uint8_t Kinematic = 0;               ///< Controller mode before admission.
            std::uint8_t Played = 0;                  ///< Last reaction consumed by this copy.
            std::uint8_t Generation = 0;              ///< Last observed life of this spawn.
            bool Known = false;                       ///< Has an initial reaction baseline.
            bool Swinging = false;                    ///< The previous sample requested a swing.
            Magazine Shots = {};                      ///< Host firing progress for this incarnation.
            bool Pending = false;                     ///< Awaiting the local weapon's melee state.
            std::uint64_t RetryWeapon = 0;            ///< Avoid retrying an unavailable model every frame.
            bool Reloading = false;                   ///< Host is reloading outside the ordinary empty-magazine path.
            bool Reloaded = false;                    ///< The local gun has accepted the request.
        };

        /// @param brain Native AI slot.
        /// @param pose Host lifetime if already known.
        /// @return Current occupant's tracking state with the original kinematic flag retained.
        Control& ControlFor(black::AIBrain& brain, const Pose* pose) noexcept;

        /// @param body Guest's current native actor.
        /// @param pose Host identity and generation in the latest pose.
        /// @param equipment Latest host assignment for that life, if available.
        /// @param now Monotonic time for failed model retries.
        void ApplyLoadout(black::Character& body, const Pose& pose, const Loadout* equipment, std::uint64_t now);

        /// @param rig Character receiving an animation request.
        /// @param request Native hit information to include in the next pose.
        void Record(const black::WeaponRig& rig, const black::AnimationRequest& request);
        /// @param brain Controlled actor.
        /// @param control State of the local animation.
        /// @param pose Latest host instructions.
        void Act(black::AIBrain& brain, Control& control, const Pose& pose);

        std::array<Wound, protocol::NPCCount> wounds = {};     ///< Last animation per host actor.
        foundry::GPointer<black::AnimationRequest> reaction;   ///< Title scratch for a hit request.
        std::array<Control, protocol::NPCCount> controls = {}; ///< Indexed by native brain slot.
        std::uint8_t nextGeneration = 0;                       ///< Next character wave on the host.
        std::array<Casualty, protocol::NPCCount> retired = {}; ///< Suppress resurrection by packets already in flight.
        std::size_t nextRetired = 0;                           ///< Next death entry.
        std::uint64_t lastUpdate = 0;                          ///< Monotonic time for deferring replacement bodies.
        std::uint64_t nextSpawn = 0;                           ///< Deadline to retry missing spawn lookups.
        static constexpr std::uint64_t InputLifetime = 250;    ///< Stop acting on old input after a quarter second.
        std::uint32_t authority = 0;                           ///< Host incarnation owning the AI in this unit.
        bool suspended = false;                                ///< A host pause or a missing stream holds positions without running local AI.
        PartnerPool reserve;                                   ///< Extra slots for players outside the mission AI roster.
        foundry::GPointer<black::CollisionLayers> contacts;    ///< Live solver with overlapping partners excluded.
        bool changedContacts = false;                          ///< Whether to restore the solver's original player pair.
        bool spawning = false;                                 ///< A partner is checking native collision headroom.
        WaveSchedule waves;                                    ///< Additional passes before the linked mission wave.
        std::uint64_t nextWave = 0;                            ///< Earliest retry in milliseconds.
        std::uint8_t waveSerial = 0;                           ///< Separate successive cohorts using one origin.
        const RoomSettings& settings;                          ///< Host authority for combat and spawns.
        struct Sightings;
        Sightings* scan = nullptr;                                  ///< Current title-thread sight check, scoped to a single enemy.
        API& network;                                               ///< Title-thread session.
        std::array<foundry::GPointer<void>, Capacity> placements{}; ///< Title-owned placement blocks retained across missions.
        std::array<PartnerState, Capacity> partners{};              ///< Slot to living character mapping.
        std::array<Pose, protocol::NPCCount> poses{};               ///< Most recent complete set.
        std::size_t count = 0;                                      ///< Populated entries.
        std::uint64_t lastReceived = 0;                             ///< Staleness deadline origin.
        std::uint8_t load = 0;                                      ///< Local mission incarnation.
        foundry::GPointer<void> targetBlock;                        ///< Alignment backing for target.
        foundry::GPointer<black::Vector4> target;                   ///< Reused aligned title vector.
        bool active = false;                                        ///< Between world setup and teardown.
    };
}
