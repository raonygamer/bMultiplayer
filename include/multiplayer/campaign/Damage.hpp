#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Events.hpp>

namespace bjit::hook
{
    class InstructionContext;
}

namespace multiplayer::campaign
{
    class Armory;
    class Sightline;
    class Combat;
    class Injuries;
    class Projectiles;
    class Scorecard;

    /// Host decisions for damage to mission characters.
    class MULTIPLAYER_API Damage
    {
    public:
        /// @param service Current participation.
        /// @param characters Actor lookup and ownership.
        /// @param channel Ordered world events.
        /// @param replay Partner responsible for the active pellet, if any.
        /// @param explosives Ownership of the active explosion.
        /// @param patients Server health of the remote players.
        /// @param ledger Host accounting for confirmed enemy deaths.
        Damage(API& service, Actors& characters, Events& channel, const Combat& replay, const Projectiles& explosives, Injuries& patients, Scorecard& ledger);

        /// Release storage for native hit directions.
        ~Damage();

        /// @param hooks Runtime lifetime group.
        /// @return Whether the damage paths are available.
        bool Install(foundry::HookGroup& hooks);
        /// @param event Confirmed death from the host.
        /// @param world Active mission.
        void Apply(const Event& event, black::World& world);
        /// @param slot Active remote seat.
        /// @param world Server mission.
        /// @param supplies Server equipment and action clock.
        /// @param sight Short-range obstruction checks.
        void Strike(std::uint8_t slot, black::World& world, Armory& supplies, Sightline& sight);

    private:
        /// @param enemy Whether the victim was an enemy before the native call.
        /// @param shooter Source of the fatal hit.
        /// @param key Name of the victim's spawn.
        /// @param noise Native noise class.
        /// @param part Hit part.
        /// @param direction Incoming ray.
        /// @param power Damage inflicted.
        void Send(bool enemy, black::Character* shooter, Identity key, unsigned noise, unsigned part, const black::Vector4& direction, float power);

        /// @param vector Untrusted hit direction.
        /// @return Whether the aligned argument now contains a valid unit vector.
        bool Direction(const black::Vector4& vector);

        /// @param cpu Native contact after player collision filtering.
        /// @param power Health loss resolved by the title.
        void ResolveImpact(bjit::hook::InstructionContext& cpu, float power);

        /// Retains the victim's identity across a lethal blast or collision.
        /// @tparam Hit Callable for the original damage path.
        /// @param body Victim before environmental damage.
        /// @param hit Apply the original blast, collision or crush.
        /// @param origin Centre of an explosion, when known.
        /// @param power Native damage or impulse.
        /// @param side The team that triggered the blast or moved the collider.
        template <typename Hit>
        void Impact(foundry::GPointer<black::Character> body, Hit hit, const black::Vector4* origin, float power, unsigned side);

        /// @return Owner of a partner strike or bullet currently in the damage handler.
        std::uint8_t GetAttacker() const noexcept;

        foundry::GPointer<void> allocation;    ///< Base of the aligned native direction.
        API& network;                          ///< Live room.
        Actors& actors;                        ///< Character ownership.
        Events& events;                        ///< Ordered world operations.
        foundry::GPointer<black::Vector4> ray; ///< Reusable aligned title argument.
        const Combat& shots;                   ///< Replay context borrowed from the campaign.
        const Projectiles& projectiles;        ///< Guest ordnance before returning from the blast.
        Injuries& injuries;                    ///< Server health for partner hits.
        Scorecard& scores;                     ///< Confirmed casualties by participant.
        std::uint8_t source = Unassigned;      ///< Partner responsible for a melee strike or delayed explosion.
        std::uint8_t kind = 0;                 ///< Native kill category awaiting the corresponding death.
        Identity pending = {};                 ///< Physics victim not yet reported through the normal death path.
        bool applying = false;                 ///< Reentry guard during native death playback.
    };
}
