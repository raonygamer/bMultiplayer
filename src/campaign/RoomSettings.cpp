#include <multiplayer/campaign/RoomSettings.hpp>

namespace multiplayer::campaign
{
    void RoomSettings::Update(API& network) noexcept
    {
        const auto room = network.GetRoom();
        const auto identity = network.GetParticipant(0);
        if (host != identity || room.Local >= Capacity)
        {
            active.reset();
            host = identity;
        }
        if (room.Mode == Role::Host)
        {
            if (!active)
                Set(network, preferences);
        }
        else if (room.Mode == Role::Guest && room.Local < Capacity)
        {
            if (auto rules = ServerRules::Decode(network.GetValue(ServerRules::Channel)))
                active = rules;
        }
        else
        {
            active.reset();
        }
    }

    bool RoomSettings::Set(API& network, const ServerRules& settings) noexcept
    {
        auto data = settings.Encode();
        if (network.GetRoom().Mode != Role::Host || !ServerRules::Decode(data))
            return false;
        // Rooms using the original rules still speak the four-byte format.
        Bytes wire(data);
        if (settings.RespawnHealth == ServerRules::FullHealth && settings.RegroupDelay == ServerRules::DefaultRegroup && !settings.FriendlyFire &&
            settings.EnemyCount == ServerRules::Unit && settings.EnemyHealth == ServerRules::Unit && settings.EnemyDamage == ServerRules::Unit)
        {
            data[0] = 1;
            wire = wire.first(4);
        }
        if (!network.Publish(ServerRules::Channel, wire))
            return false;
        host = network.GetParticipant(0);
        preferences = settings;
        active = settings;
        return true;
    }
}
