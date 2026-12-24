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
        const auto data = settings.Encode();
        if (network.GetRoom().Mode != Role::Host || !ServerRules::Decode(data) || !network.Publish(ServerRules::Channel, data))
            return false;
        host = network.GetParticipant(0);
        preferences = settings;
        active = settings;
        return true;
    }
}
