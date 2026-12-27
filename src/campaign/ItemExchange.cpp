#include <multiplayer/campaign/WorldItems.hpp>

#include <foundry/black/Weapon.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using black::PickupManager;
    using black::World;
    using foundry::GPointer;

    using protocol::ItemAction;
    using protocol::ItemInput;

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
        // Mission history, two pools of placements and poses, and pending decisions.
        if (pending.size() < 2048 + ground.size() * 4 + 64)
            pending.push_back(message);
    }

    void WorldItems::Publish(Exchange action, const Parcel& item)
    {
        auto* share = action == Exchange::Move ? Shares(item) : nullptr;
        if (share)
            share->Move(item);
        for (std::uint8_t i = 1; i < Capacity; ++i)
            if (peers[i].Ready && peers[i].Identity && peers[i].Identity == network.GetParticipant(i) &&
                (!share || share->Portion(network.GetMember(i))))
                Send(i, { action, 0, item });
    }

    void WorldItems::Begin(Exchange action, const Parcel& item)
    {
        if (!++sequence)
            ++sequence;
        auto verb = item.Dropped ? ItemAction::Recover : ItemAction::Take;
        if (action == Exchange::Offer)
            verb = ItemAction::Drop;
        const ItemInput input = { .Key = item.Key, .Ticket = sequence, .Verb = verb, .Category = static_cast<std::uint8_t>(item.Kind), .Variant = item.Variant };
        if (!network.RequestItem(input))
        {
            if (selection)
            {
                selection.reset();
                Report("DROP CANCELLED");
            }
            return;
        }
        request = Transfer{ action, sequence, item };
        until = clock + Transfer::ReplyTimeout;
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
        if (!actor || !Transfer::InReach(actor->Feet, message.Item.Point, body.Diameter, body.Height) || !Supplies::CanTake(manager, body, item))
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
        const bool sent = network.RequestItem({ .Ticket = request->Ticket, .Verb = committed ? ItemAction::Confirm : ItemAction::Cancel });
        if (selection)
            Report(committed && sent ? "DROPPED" : "DROP CANCELLED");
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
    }
}
