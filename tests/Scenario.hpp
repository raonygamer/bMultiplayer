#pragma once

#include <multiplayer/campaign/WorldEvents.hpp>
#include <multiplayer/session/Session.hpp>

#include <foundry/black/ProjectilePool.hpp>
#include <foundry/debug/http/ModCommand.hpp>
#include <foundry/events/EventBus.hpp>

#include <array>
#include <map>
#include <string>
#include <string_view>

/// Integration testing on a private pair of game instances.
namespace multiplayer::tests
{
    /// Typed, fixed operations for driving BLACK's handlers on the title thread.
    class Scenario
    {
    public:
        /// @param service Live instance.
        /// @param campaign World and recovery state.
        /// @param supplies Server loadout for controlled equipment changes.
        /// @param hooks Session hook group for observing native title operations.
        Scenario(session::Session& service, campaign::WorldEvents& campaign, campaign::Armory& supplies, foundry::HookGroup& hooks);

        /// Observe each live attacker while a test is following a battle.
        void Observe();

    private:
        /// @param world Resident mission.
        /// @param slot Local body at zero, server partner otherwise.
        /// @param index Compact prop in the active mission unit.
        /// @param kind Direction or strength of the test contact.
        /// @return Registered body used for this hit.
        static foundry::debug::http::JSON Impact(black::World& world, unsigned slot, unsigned index, std::string_view kind);

        /// @param id Local actor around which to run both enemy searches.
        /// @return The nearest threat and local warning list.
        static foundry::debug::http::JSON Threats(std::uint64_t id);
        /// @return The native result of requesting a character while all unused behaviour entries are reserved.
        static foundry::debug::http::JSON Saturate();
        /// @return Destinations for a regular assignment and three broken links.
        static foundry::debug::http::JSON FormationTargets();

        /// Hand separation and weapon at the original skinned draw.
        struct GripSample
        {
            std::uint64_t Owner = 0;                                                       ///< Spawn seen on this draw.
            unsigned Sequence = 0;                                                         ///< Submission serial for this slot.
            std::uint64_t Weapon = 0;                                                      ///< Resource identifier at submission.
            float Distance = 0.f;                                                          ///< Metres between the two wrists.
            std::array<black::MuzzleTransform, black::WeaponBones::SoldierJoints> Bones{}; ///< Captured for the optional pose checks.
            black::MuzzleTransform Socket{};                                               ///< Actual queued model attachment.
            black::MuzzleTransform Magazine{};                                             ///< A moving attachment sharing the gun's vertex buffer.
            std::array<black::MuzzleTransform, 7> Equipment{};                             ///< Local rigid mounts, excluding the animated magazine.
            unsigned Count = 0;                                                            ///< Number of active mounts.
            bool Detached = false;                                                         ///< The renderer has separate magazine and gun draws.
            bool Modified = false;                                                         ///< Draw reads a private set of transforms.
        };

        std::array<GripSample, Capacity + protocol::NPCCount> grips{}; ///< Most recent partner or AI draw.

        /// First projectile direction as delivered to the title.
        struct Trajectory
        {
            std::uint64_t Owner = 0;          ///< Spawn firing from this slot.
            unsigned Sequence = 0;            ///< Count of observed discharges.
            std::array<float, 4> Direction{}; ///< Actual shot including spread.
        };

        std::array<Trajectory, protocol::NPCCount> shots{}; ///< Native AI shot history.
        std::uint64_t aimedShot = 0;                        ///< Enemy whose next synchronous test shot is aimed at the chosen operator.
        black::Vector4 aimPoint = {};                       ///< Chest of the test target, in world space.

        /// Positional play calls at the return from SoundChannel::Play.
        struct Playback
        {
            std::uint32_t Attempts = 0; ///< Requests made by this voice slot.
            std::uint32_t Accepted = 0; ///< Successful non-muted play calls.
            float Duration = 0;         ///< End of the last nonzero mono sample in seconds.
            bool Quiet = false;         ///< Per-voice suppressor selection passed to the accepted play call.
            std::uint64_t Sample = 0;   ///< Last wave key.
            float Gain = 0.f;           ///< Last request's gain.
        };

        std::map<std::uint32_t, Playback> playback; ///< Per-slot counts, observed only in scenario builds.

        /// Title-side trajectory, captured after BLACK accepts a travelling bullet.
        struct BulletSample
        {
            unsigned Sequence = 0;         ///< Successful launches since boot.
            black::Vector4 Origin = {};    ///< Argument passed to the native spawn.
            black::Vector4 Direction = {}; ///< Direction including spread.
            float Reach = 0.f;             ///< Distance to the first contact.
        };

        std::array<BulletSample, Capacity> bullets{}; ///< Last shot from each direct partner.

        /// Actual sound requests observed at a dictionary or in the positional queue.
        struct Cue
        {
            std::uint64_t Key; ///< Chosen sample.
            float Time;        ///< Local mission clock.
            Vector Position;   ///< Listener-relative tests compare this against the partner.
            bool Local;        ///< Weapon dictionary lookup on the shooter.
            bool Accepted;     ///< Found or accepted as a positional voice.
        };

        std::array<Cue, 96> cues{}; ///< Bounded history, independent of the gameplay clock.
        std::size_t cueCount = 0;   ///< Number written since scenario startup.

        /// Tracks one-frame requests even between debugger polls.
        struct GestureSample
        {
            std::uint32_t Current = 0; ///< Most recent request, including idle.
            std::uint32_t Last = 0;    ///< Most recent non-idle request.
            std::uint32_t Count = 0;   ///< Total non-idle requests.
        };

        /// Launches and impacts for one side of the native projectile pool.
        struct Ordnance
        {
            std::uint32_t Hand = 0;                   ///< Hand grenades.
            std::uint32_t Launcher = 0;               ///< Launched grenades, including the rifle attachment.
            std::uint32_t Rockets = 0;                ///< Rocket launch requests.
            std::uint32_t Detonated = 0;              ///< Grenades and rockets detonated by the title.
            std::array<black::Vector4, 4> Frame = {}; ///< Last transform passed to the projectile pool.
            black::Vector4 Velocity = {};             ///< Native launch vector.
            std::uint64_t Effect = 0;                 ///< Trail resource or throw mode.
            black::Vector4 Impact = {};               ///< Latest detonation in world space.
        };

        /// One partner kill as observed by BLACK on the server.
        struct Casualty
        {
            std::uint64_t Victim = 0;       ///< Mission or reinforcement key, independent of the reused controller.
            std::uint8_t Seat = Unassigned; ///< Actual attacker in the native death call.
        };

        /// First live frame of one member of a scripted attack.
        struct Arrival
        {
            std::uint64_t Source; ///< Mission entrance that owns the arrival.
            black::Vector4 Feet;  ///< First position observed on this machine.
        };

        std::map<std::uint64_t, Arrival> observed;                             ///< Each original or bonus attacker's first live frame.
        bool watching = false;                                                 ///< Collect attackers each simulation frame during one defence.
        bool reacquired = false;                                               ///< The interrupted attacker selected another valid target.
        bool interrupt = false;                                                ///< Arm a single native target loss on the server.
        std::uint64_t interrupted = 0;                                         ///< Placement that lost sight of its target during movement.
        bool continued = false;                                                ///< The same action reached its native movement and timeout checks.
        std::array<Casualty, 64> casualties = {};                              ///< Most recent deaths in order across the defence.
        std::size_t casualtyCount = 0;                                         ///< Total entries since boot, including previous levels.
        std::array<GestureSample, Capacity> gestures = {};                     ///< Native partner animation requests.
        std::array<Ordnance, black::ProjectilePool::Player + 1> ordnance = {}; ///< Native side IDs run from Enemy to Player.
        unsigned lastImpact = 0;                                               ///< Side of the latest detonation across the pool.
        std::uint32_t collisions = 0;                                          ///< Kills from moving bodies or scenery.
        std::uint32_t blasts = 0;                                              ///< Native kills recorded in the explosion category.
        std::uint32_t kills = 0;                                               ///< Native score updates in this copy.
        std::uint32_t flashes = 0;                                             ///< Animated partner shots accepted by the particle queue.
        std::uint32_t tracers = 0;                                             ///< Segments that acquired a tracer slot.
        std::uint32_t sounds = 0;                                              ///< Shots delivered to a bound voice.
        std::uint32_t noises = 0;                                              ///< AI hearing events originating from partners.
        std::array<unsigned, 6> kitEffects = {};                               ///< First aid, kit sound, message, counter, refused and accepted pickups.
        std::string difficulty;                                                ///< ID most recently focused by the difficulty page, including mod rows.
        std::map<std::string, std::string> statistics;                         ///< Last personal totals shown on the Operator Profile page.
        foundry::events::EventBus::Subscription profile;                       ///< Observes the title's formatted career data.
        foundry::events::EventBus::Subscription preview;                       ///< Watches focus without changing the profile.
        foundry::debug::http::ModCommand command;                              ///< Owned until test mod teardown.
    };
}
