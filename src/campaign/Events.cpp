#include <multiplayer/campaign/Events.hpp>

#include <foundry/Logger.hpp>

namespace multiplayer::campaign
{
    Events::Events(API& service) :
        network(service)
    {
    }

    void Events::Post(Event event, bool relay)
    {
        const auto room = network.GetRoom();
        const auto* local = network.GetPlayer(room.Local);
        if (!local || !local->Ready || (relay && room.Mode != Role::Host))
            return;
        event.Data[5] = local->Level;
        event.Data[6] = local->Load;
        if (!relay)
            event.Data[8] = room.Local;
        const auto size = event.Type() == Operation::Projectile ? event.Data.size() : Event::Short;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            if (slot == room.Local || slot == event.Actor() || (slot && room.Mode != Role::Host))
                continue;
            const auto* target = network.GetPlayer(slot);
            if (!target || !target->Ready || target->Level != local->Level)
                continue;
            event.Address(slot, target->Load);
            if (!network.Send(slot, Stream::World, Bytes(event.Data).first(size)))
                foundry::Logger::Warn("multiplayer: world queue rejected event {} for {}", event.Data[4], slot);
        }
    }

    bool Events::SendProp(std::uint8_t slot, Event event)
    {
        const auto room = network.GetRoom();
        const auto* local = network.GetPlayer(room.Local);
        const auto* target = network.GetPlayer(slot);
        if (!local || !target || !local->Ready || !target->Ready || target->Level != local->Level || target->Joining)
            return false;
        event.Data[5] = local->Level;
        event.Data[6] = local->Load;
        event.Data[8] = room.Local;
        event.Address(slot, target->Load);
        return network.Send(slot, Stream::World, Bytes(event.Data).first(Event::Short));
    }

    bool Events::Take(std::uint8_t source, const Player& local, Event& event)
    {
        const auto room = network.GetRoom();
        if (source == room.Local || (room.Mode != Role::Host && source))
            return false;
        const auto* sender = network.GetPlayer(source);
        if (!sender)
            return false;
        for (unsigned attempt = 0; attempt < 32; ++attempt)
        {
            const auto size = network.Receive(source, Stream::World, event.Data);
            if (!size)
                break;
            // A host can be between missions before the first retransmission of
            // its retry. The flow record still identifies both ends of this load.
            const bool flow = source == 0 && event.Type() == Operation::Flow;
            if (size != (event.Type() == Operation::Projectile ? event.Data.size() : Event::Short) ||
                (!flow && (!sender->Ready || sender->Level != local.Level)) ||
                event.Data[5] != local.Level || event.Data[6] != sender->Load ||
                event.Actor() >= Capacity || event.Actor() == room.Local || (source && source != event.Actor()))
                continue;
            if (!event.Targets(local.Load))
                continue;
            if (source && (event.Type() == Operation::Death || event.Type() == Operation::Flow))
                continue;
            return true;
        }
        return false;
    }
}
