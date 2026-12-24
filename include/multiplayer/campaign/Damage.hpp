#pragma once

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Events.hpp>

namespace multiplayer::campaign
{
    /// Host decisions for damage to mission characters.
    class Damage
    {
    public:
        /// @param service Current participation.
        /// @param characters Actor lookup and ownership.
        /// @param channel Ordered world events.
        Damage(API& service, Actors& characters, Events& channel);

        /// @param hooks Runtime lifetime group.
        /// @return Whether the damage paths are available.
        bool Install(foundry::HookGroup& hooks);
        /// @param event Confirmed death from the host.
        /// @param world Active mission.
        void Apply(const Event& event, black::World& world);
        /// @param event Guest melee request.
        /// @param world Active mission.
        void Strike(const Event& event, black::World& world);

    private:
        /// @param shooter Source of the fatal hit.
        /// @param key Name of the victim's spawn.
        /// @param noise Native noise class.
        /// @param part Hit part.
        /// @param direction Incoming ray.
        /// @param power Damage inflicted.
        void Send(black::Character* shooter, Identity key, unsigned noise, unsigned part, const black::Vector4& direction, float power);

        /// @param vector Untrusted hit direction.
        /// @return Whether the aligned argument now contains a valid unit vector.
        bool Direction(const black::Vector4& vector);

        /// @param body Victim before environmental damage.
        /// @param hit Apply the original blast, collision or crush.
        /// @param origin Centre of an explosion, when known.
        /// @param power Native damage or impulse.
        /// @param player Whether this was a local player's hit.
        template <typename Hit>
        void Impact(foundry::GPointer<black::Character> body, Hit hit, const black::Vector4* origin, float power, bool player);

        API& network;                          ///< Live room.
        Actors& actors;                        ///< Character ownership.
        Events& events;                        ///< Ordered world operations.
        foundry::GPointer<black::Vector4> ray; ///< Reusable aligned title argument.
        bool applying = false;                 ///< Reentry guard during native death playback.
    };
}
