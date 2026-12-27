#include <multiplayer/campaign/Injuries.hpp>
#include <multiplayer/campaign/WorldItems.hpp>

#include <foundry/black/Weapon.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using black::PickupManager;
    using black::World;
    using foundry::GPointer;

    namespace
    {
        /// @param actor Latest position accepted by the host.
        /// @param item Position of the pickup in the host's world.
        /// @return Whether the actor is in reach, allowing for one-way latency.
        bool Nearby(const Player& actor, const black::Pickup& item)
        {
            const auto x = actor.Feet[0] - item.Position[0];
            const auto y = actor.Feet[1] - item.Position[1];
            const auto z = actor.Feet[2] - item.Position[2];
            return x * x + z * z < 9.f && std::abs(y) < 2.5f;
        }
    }

    void WorldItems::Send(std::uint8_t slot, const Transfer& message)
    {
        auto& pending = peers[slot].Outbox;
        if (pending.empty() && events.SendTo(slot, message.Encode()))
            return;
        if (message.Action == Exchange::Move)
        {
            // Keep one unsent pose per item. A slow peer must still receive
            // ownership changes and the final resting position.
            const auto prior = std::find_if(pending.rbegin(), pending.rend(), [&](const Transfer& queued)
            {
                return queued.Action == Exchange::Move && queued.Item.Key == message.Item.Key;
            });
            if (prior != pending.rend())
            {
                *prior = message;
                return;
            }
        }
        // One full mission history plus all 64 world slots and pending decisions.
        if (pending.size() < 2304)
            pending.push_back(message);
    }

    void WorldItems::Publish(Exchange action, const Parcel& item)
    {
        for (std::uint8_t i = 1; i < Capacity; ++i)
            if (peers[i].Ready && peers[i].Identity && peers[i].Identity == network.GetParticipant(i))
                Send(i, { action, 0, item });
    }

    void WorldItems::Cancel(std::uint8_t slot)
    {
        auto& peer = peers[slot];
        if (peer.Held && peer.Held->Action == Exchange::Offer && Enabled())
            Remove(peer.Held->Item);
        peer.Held.reset();
    }

    void WorldItems::Request(std::uint8_t source, Transfer offer)
    {
        auto& peer = peers[source];
        const auto* actor = network.GetPlayer(source);
        if (!actor || !peer.Ready || !protocol::IsNewer(offer.Ticket, peer.Last))
            return;
        peer.Last = offer.Ticket;
        const auto reject = [&]
        {
            Send(source, { Exchange::Reject, offer.Ticket, {} });
        };
        auto& item = offer.Item;
        if (peer.Held || actor->Down || actor->Joining || !actor->InMission || !actor->Ready || !actor->Unit || item.Unit != actor->Unit ||
            network.GetSampleAge(source) > 500)
            return reject();
        auto& manager = **PickupManager::Current;
        if (offer.Action == Exchange::Claim)
        {
            const auto slot = Locate(item);
            if (!slot || !Nearby(*actor, manager.Items[*slot]))
                return reject();
            const auto authoritative = Identify(manager.Items[*slot]);
            if (!authoritative || !authoritative->Same(item) || (ground[*slot] && ground[*slot]->Reserved))
                return reject();
            for (const auto& other : peers)
                if (other.Held && other.Held->Item.Same(item))
                    return reject();
            item = *authoritative;
        }
        else
        {
            item.Owner = source;
            if (!Supplies::Valid(manager, item) || actor->Unit != unit)
                return reject();
            const auto cost = Armory::Contents(item);
            if (!cost || !armory.Deposit(source, *cost, false))
                return reject();
            if (offer.Action == Exchange::Swap)
            {
                if (!peer.Replaced || item.Kind != ItemKind::Weapon || manager.Catalog->Equipment[item.Variant].Weapon != *peer.Replaced)
                    return;
                peer.Replaced.reset();
            }
            item.Key = ++serial;
            item.Dropped = true;
            if (!Place(item, offer.Action == Exchange::Offer, actor))
                return reject();
            if (offer.Action == Exchange::Swap)
            {
                if (!armory.Deposit(source, *cost, true))
                    return Remove(item);
                return Publish(Exchange::Place, item);
            }
        }
        peer.Held = offer;
        peer.Expires = clock + Transfer::HoldTimeout;
        Send(source, { Exchange::Grant, offer.Ticket, item });
    }

    void WorldItems::Reply(const Transfer& message)
    {
        if (!request || request->Ticket != message.Ticket || request->Action == Exchange::Grant)
            return;
        if (message.Action == Exchange::Reject)
        {
            if (selection)
                Report("NO SPACE FOR DROP");
            selection.reset();
            request.reset();
            return;
        }
        if (request->Action == Exchange::Offer)
        {
            const auto& item = message.Item;
            const auto& asked = request->Item;
            const bool matches = item.Dropped && item.Key && item.Kind == asked.Kind && item.Variant == asked.Variant && item.Amount == asked.Amount && item.Owner == network.GetRoom().Local;
            request = message;
            return Finish(matches && selection && Supplies::Give(World::Get()->Local, *selection));
        }
        if (!request->Item.Same(message.Item))
            return Finish(false);
        request = message;
        until = clock + 700;
        if (message.Item.Kind != ItemKind::Weapon)
            return;
        auto& body = World::Get()->Local;
        auto& carried = body.Carried;
        const auto index = Locate(message.Item);
        if (!index)
            return Finish(false);
        auto& manager = **PickupManager::Current;
        auto& item = manager.Items[*index];
        const auto* actor = network.GetPlayer(network.GetRoom().Local);
        if (!actor || !Nearby(*actor, item) || !Supplies::CanTake(manager, body, item))
            return Finish(false);
        const auto previous = manager.Nearest;
        manager.Nearest = GPointer<black::Pickup>::Of(&item);
        granting = true;
        black::Inventory::BeginTake(GPointer<black::Inventory>::Of(&carried), 1);
        granting = false;
        // BeginTake calls Remove synchronously. If nothing was collected, release the reservation.
        if (request)
            Finish(false);
        manager.Nearest = previous && !previous->Removing ? previous : nullptr;
    }

    void WorldItems::Finish(bool committed)
    {
        Send(0, { committed ? Exchange::Commit : Exchange::Cancel, request->Ticket, request->Item });
        if (selection)
            Report(committed ? "DROPPED" : "DROP CANCELLED");
        request.reset();
        selection.reset();
    }

    void WorldItems::Receive(std::uint8_t source, const Event& event)
    {
        if (!Enabled() || source >= Capacity)
            return;
        const auto message = Transfer::Decode(event);
        if (!message || !message->Allows(source))
            return;
        auto item = message->Item;
        if (!source)
        {
            if (network.GetRoom().Mode != Role::Guest)
                return;
            switch (message->Action)
            {
            case Exchange::Synced:
                synced = true;
                break;
            case Exchange::Move:
                Move(item);
                break;
            case Exchange::Place: {
                if (const auto existing = Locate(item); item.Key && item.Dropped && existing)
                {
                    if (item.Kind == ItemKind::Ammo && item.Amount && item.Amount < ground[*existing]->Item.Amount)
                        ground[*existing]->Item.Amount = item.Amount;
                    break;
                }
                if (!item.Key || !item.Dropped || !item.Unit)
                    break;
                const auto queued = std::ranges::find_if(waiting, [&](const Parcel& value)
                {
                    return value.Same(item);
                });
                if (queued != waiting.end())
                {
                    if (item.Kind == ItemKind::Ammo && item.Amount && item.Amount < queued->Amount)
                        queued->Amount = item.Amount;
                    break;
                }
                if (waiting.size() < ground.size() && (!item.Available(unit) || !Place(item, false)))
                    waiting.push_back(item);
                break;
            }
            case Exchange::Remove:
                if (item.Key)
                {
                    Remove(item);
                    Remember(item);
                }
                break;
            case Exchange::Grant:
            case Exchange::Reject:
                Reply(*message);
                break;
            default:
                break;
            }
            return;
        }
        if (network.GetRoom().Mode != Role::Host)
            return;
        auto& peer = peers[source];
        switch (message->Action)
        {
        case Exchange::Ready:
            if (peer.Ready)
                break;
            peer.Ready = true;
            for (const auto& prior : taken)
                Send(source, { Exchange::Remove, 0, prior });
            for (const auto& placed : ground)
                if (placed && !placed->Reserved)
                {
                    Send(source, { Exchange::Place, 0, placed->Item });
                    if (placed->Item.Basis != PackedBasis{})
                        Send(source, { Exchange::Move, 0, placed->Item });
                }
            Send(source, { Exchange::Synced, 0, {} });
            break;
        case Exchange::Claim:
        case Exchange::Offer:
        case Exchange::Swap:
            Request(source, *message);
            break;
        case Exchange::Cancel:
            if (peer.Held && peer.Held->Ticket == message->Ticket)
                Cancel(source);
            break;
        case Exchange::Commit: {
            if (!peer.Held || !peer.Held->Accepts(*message))
                return;
            const auto reserved = *peer.Held;
            peer.Held.reset();
            const auto& entry = reserved.Item;
            if (reserved.Action == Exchange::Offer)
            {
                if (const auto slot = Locate(entry))
                {
                    const auto cost = Armory::Contents(entry);
                    if (!cost || !armory.Deposit(source, *cost, true))
                        return Remove(entry);
                    ground[*slot]->Reserved = false;
                    const auto& placed = ground[*slot]->Item;
                    Publish(Exchange::Place, placed);
                    if (placed.Basis != PackedBasis{})
                        Publish(Exchange::Move, placed);
                }
            }
            else
            {
                if (auto gain = Armory::Contents(entry))
                {
                    if (entry.Dropped && entry.Kind == ItemKind::Ammo)
                        gain->Amount -= item.Amount;
                    armory.Issue(source, *gain);
                }
                else if (entry.Kind == ItemKind::Kit && entry.Variant)
                    injuries.FirstAid(source);
                if (entry.Dropped && entry.Kind == ItemKind::Ammo && item.Amount)
                {
                    if (const auto index = Locate(entry))
                    {
                        ground[*index]->Item.Amount = item.Amount;
                        Publish(Exchange::Place, ground[*index]->Item);
                    }
                    break;
                }
                if (entry.Kind == ItemKind::Weapon)
                    if (const auto* actor = network.GetPlayer(source); actor && actor->Weapon)
                        peer.Replaced = actor->Weapon - 1;
                Remove(entry);
                Remember(entry);
                Publish(Exchange::Remove, entry);
            }
            break;
        }
        default:
            break;
        }
    }
}
