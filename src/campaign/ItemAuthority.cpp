#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Injuries.hpp>
#include <multiplayer/campaign/Sightline.hpp>
#include <multiplayer/campaign/WorldItems.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using protocol::ItemAction;
    using protocol::ItemInput;

    void WorldItems::Service(std::uint8_t slot, const Player& player)
    {
        auto& peer = peers[slot];
        const auto placement = network.GetPlacement(slot);
        if (peer.Body != placement || peer.Unit != player.Unit)
        {
            if (peer.Unit != player.Unit || !placement)
                Cancel(slot);
            peer.Switching.reset();
            peer.Body = placement;
            peer.Unit = player.Unit;
            peer.History = {};
            peer.Cursor = 0;
        }
        if (!placement)
            return;
        if (!peer.Ready)
        {
            for (const auto& prior : taken)
                Send(slot, { Exchange::Remove, 0, prior });
            for (const auto& placed : ground)
                if (placed && !placed->Reserved)
                {
                    Send(slot, { Exchange::Place, 0, placed->Item });
                    if (placed->Item.Basis != PackedBasis{})
                        Send(slot, { Exchange::Move, 0, placed->Item });
                }
            Send(slot, { Exchange::Synced, 0, {} });
            peer.Ready = true;
        }
        if (player.Down)
        {
            peer.Switching.reset();
            return;
        }
        const auto* body = actors.Partner(slot);
        if (!body)
            return;
        const auto last = (peer.Cursor + peer.History.size() - 1) % peer.History.size();
        if (!peer.Cursor || clock - peer.History[last].At >= 20)
            peer.History[peer.Cursor++ % peer.History.size()] = { player.Feet, body->Height, clock };

        // The guest's quick drop can reach the ordered channel before the
        // datagram selecting the other gun. Only the server can finish the draw.
        const auto drawing = [&](const ItemInput& pending)
        {
            if (pending.Verb != ItemAction::Drop || pending.Category != static_cast<unsigned>(ItemKind::Weapon))
                return false;
            const auto cost = Armory::Contents({ 0, {}, 0, ItemKind::Weapon, pending.Variant });
            return cost && (!player.Weapon || cost->ID + 1 == player.Weapon);
        };
        if (peer.Switching && (!drawing(*peer.Switching) || clock >= peer.DrawUntil))
        {
            const auto pending = *peer.Switching;
            peer.Switching.reset();
            Request(slot, pending);
        }
        ItemInput input;
        while (network.TakeItem(slot, input))
        {
            if (!input.Receipt())
            {
                if (!peer.Switching && !peer.Held && drawing(input))
                {
                    peer.Switching = input;
                    peer.DrawUntil = clock + 500;
                    continue;
                }
                Request(slot, input);
                continue;
            }
            if (peer.Switching && peer.Switching->Ticket == input.Ticket)
                peer.Switching.reset();
            if (!peer.Held || peer.Held->Ticket != input.Ticket)
                continue;
            if (input.Verb == ItemAction::Cancel || !Commit(slot))
            {
                Cancel(slot);
                if (input.Verb == ItemAction::Confirm)
                    Send(slot, { Exchange::Reject, input.Ticket, {} });
            }
        }
    }

    bool WorldItems::Reachable(std::uint8_t slot, const Vector& position)
    {
        const auto* body = actors.Partner(slot);
        const auto* actor = network.GetPlayer(slot);
        if (!body || !actor)
            return false;
        const auto test = [&](const Vector& point, float height)
        {
            if (!Transfer::InReach(point, position, body->Diameter, height))
                return false;
            auto from = point;
            from[1] += height * .65f;
            auto to = position;
            to[1] += .08f;
            return sight.Clear(*black::World::Get(), from, to);
        };
        if (test(actor->Feet, body->Height))
            return true;
        const auto& peer = peers[slot];
        for (std::size_t i = 0; i < std::min(peer.Cursor, peer.History.size()); ++i)
        {
            const auto& sample = peer.History[(peer.Cursor - 1 - i) % peer.History.size()];
            if (clock - sample.At > 150)
                break;
            if (sample.Feet != actor->Feet && test(sample.Feet, sample.Height))
                return true;
        }
        return false;
    }

    void WorldItems::Cancel(std::uint8_t slot)
    {
        auto& peer = peers[slot];
        if (peer.Held && Enabled())
        {
            if (peer.Held->Action == Exchange::Offer)
                Remove(peer.Held->Item);
            if (peer.Replacement)
                Remove(*peer.Replacement);
        }
        peer.Switching.reset();
        peer.Plan.reset();
        peer.Replacement.reset();
        peer.Held.reset();
    }

    void WorldItems::Request(std::uint8_t slot, const ItemInput& input)
    {
        auto& peer = peers[slot];
        if (!protocol::IsNewer(input.Ticket, peer.Last))
            return;
        peer.Last = input.Ticket;
        const auto reject = [&]
        {
            Send(slot, { Exchange::Reject, input.Ticket, {} });
        };
        const auto* actor = network.GetPlayer(slot);
        if (!actor || !actor->Playing || actor->Down || peer.Held || peer.Unit != unit || network.GetSampleAge(slot) > 500)
            return reject();

        auto& manager = **black::PickupManager::Current;
        const bool offer = input.Verb == ItemAction::Drop;
        Parcel item{ input.Key, {}, 0, static_cast<ItemKind>(input.Category), input.Variant, unit, slot, input.Verb != ItemAction::Take };
        if (offer)
        {
            const auto cost = armory.Offer(slot, item);
            if (!cost)
                return reject();
            item.Amount = cost->Amount;
            item.Key = ++serial;
            if (!Place(item, true, actor))
                return reject();
        }
        else
        {
            const auto index = Locate(item);
            if (!index)
                return reject();
            const auto authoritative = Identify(manager.Items[*index]);
            if (!authoritative || !authoritative->Same(item))
                return reject();
            const auto& placed = ground[*index];
            if (placed && (placed->Reserved || (placed->ReleasedBy == peer.Identity && (placed->Donor || clock < placed->Locked))))
                return reject();
            for (const auto& other : peers)
                if (other.Held && other.Held->Item.Same(item))
                    return reject();
            item = *authoritative;
            if (!Reachable(slot, item.Point))
                return reject();
            if (item.Kind == ItemKind::Kit && item.Variant)
            {
                if (!injuries.Injured(slot))
                    return reject();
            }
            else
            {
                const auto plan = armory.Plan(slot, item);
                if (!plan)
                    return reject();
                if (plan->Replace)
                {
                    const auto& gun = *plan->Replace;
                    const auto variant = gun.Variant(manager);
                    if (variant < 0 || variant > 255)
                        return reject();
                    Parcel old{ ++serial, {}, gun.Amount, gun.Kind, static_cast<std::uint8_t>(variant), unit, slot, true };
                    if (!Place(old, true, actor))
                        return reject();
                    peer.Replacement = old;
                }
                peer.Plan = plan;
            }
        }
        peer.Held = Transfer{ offer ? Exchange::Offer : Exchange::Claim, input.Ticket, item };
        peer.Expires = clock + Transfer::HoldTimeout;
        Send(slot, { Exchange::Grant, input.Ticket, item });
    }

    void WorldItems::Release(const Parcel& parcel, std::uint32_t secondary)
    {
        const auto index = Locate(parcel);
        if (!index)
            return;
        auto& placed = *ground[*index];
        placed.Reserved = false;
        placed.Secondary = secondary;
        Publish(Exchange::Place, placed.Item);
        if (placed.Item.Basis != PackedBasis{})
            Publish(Exchange::Move, placed.Item);
    }

    bool WorldItems::Commit(std::uint8_t slot)
    {
        auto& peer = peers[slot];
        const auto& item = peer.Held->Item;
        const auto index = Locate(item);
        if (!index)
            return false;
        auto& placed = ground[*index];
        if (peer.Held->Action == Exchange::Offer)
        {
            const auto cost = armory.Offer(slot, item);
            const auto* balance = armory.Balance(slot);
            if (!cost || !balance || !placed || !placed->Reserved || cost->Amount != item.Amount)
                return false;
            const auto secondary = cost->Kind == ItemKind::Weapon ? balance->Secondary(cost->ID) : 0;
            if (!armory.Deposit(slot, *cost, true))
                return false;
            Release(item, secondary);
        }
        else
        {
            if (peer.Plan)
            {
                if (peer.Replacement && !Locate(*peer.Replacement))
                    return false;
                if (!armory.Collect(slot, item, *peer.Plan, placed ? placed->Secondary : 0))
                    return false;
                if (peer.Replacement)
                    Release(*peer.Replacement, peer.Plan->Secondary);
            }
            else if (!injuries.FirstAid(slot))
                return false;
            if (placed && item.Kind == ItemKind::Ammo && peer.Plan && peer.Plan->Left)
            {
                placed->Item.Amount = peer.Plan->Left;
                Publish(Exchange::Place, placed->Item);
            }
            else
            {
                Remove(item);
                Remember(item);
                Publish(Exchange::Remove, item);
            }
        }
        peer.Held.reset();
        peer.Plan.reset();
        peer.Replacement.reset();
        return true;
    }
}
