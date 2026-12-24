#include <multiplayer/campaign/Events.hpp>

#include <foundry/Logger.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    namespace
    {
        constexpr std::array<std::uint8_t, 1> CrossingFormat{ 1 }; ///< One-shot area ID and swept segment.
    }

    Events::Events(API& service) :
        network(service)
    {
    }

    void Events::Prepare(const Player& local)
    {
        const auto room = network.GetRoom();
        const auto owner = network.GetParticipant(0);
        if (owner != participant || load != local.Load)
        {
            participant = owner;
            load = local.Load;
            attached = crossings = false;
        }
        if (!owner || room.Local >= Capacity)
            return;
        if (room.Mode == Role::Host)
        {
            if (!crossings)
                crossings = network.Publish(protocol::CrossingChannel, CrossingFormat);
            return;
        }
        if (!crossings)
            crossings = std::ranges::equal(network.GetValue(protocol::CrossingChannel), CrossingFormat);
        if (const auto* host = network.GetPlayer(0))
        {
            attached = host->Ready && local.Ready && !local.Joining && host->Level == local.Level;
            hostLoad = host->Load;
        }
    }

    void Events::Post(Event event, bool relay)
    {
        const auto room = network.GetRoom();
        const auto* local = network.GetPlayer(room.Local);
        if (!local || !local->Ready || (relay && room.Mode != Role::Host))
            return;
        if (event.Type() == Operation::Crossing && (room.Mode != Role::Guest || !crossings || local->Joining))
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
            const auto* peer = network.GetPlayer(slot);
            if (event.Type() == Operation::RocketImpact && (!peer || !(peer->Stance & Player::ImpactReports)))
                continue;
            if (peer && peer->Ready && peer->Level == local->Level)
                event.Address(slot, peer->Load);
            else
            {
                // The reliable stream survives a stale position. Only queue durable
                // actions for the same host and load, never delayed shots or strikes.
                if (peer || slot || !attached || network.GetParticipant(0) != participant || local->Load != load ||
                    (event.Type() != Operation::Crossing && event.Type() != Operation::Objective && event.Type() != Operation::Prop))
                    continue;
                event.Address(slot, hostLoad);
            }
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
            if (!source && event.Type() == Operation::Crossing)
                continue;
            if (source && (event.Type() == Operation::Death || event.Type() == Operation::Flow || event.Type() == Operation::RocketImpact))
                continue;
            return true;
        }
        return false;
    }
}
