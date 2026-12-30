#include <foundry/fixes/PickupPool.hpp>
#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Injuries.hpp>
#include <multiplayer/campaign/Sightline.hpp>
#include <multiplayer/campaign/WorldItems.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using foundry::fixes::PickupPool;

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
            peer.Pending.reset();
            peer.Body = placement;
            peer.Unit = player.Unit;
            peer.History = {};
            peer.Cursor = 0;
        }
        if (!placement)
            return;
        if (!peer.Ready)
        {
            Baseline(slot);
            peer.Ready = true;
        }
        if (player.Down)
        {
            peer.Pending.reset();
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
        if (peer.Pending && (!drawing(*peer.Pending) || clock >= peer.WaitUntil))
        {
            const auto pending = *peer.Pending;
            peer.Pending.reset();
            Request(slot, pending);
        }
        ItemInput input;
        while (network.TakeItem(slot, input))
        {
            if (!input.Receipt())
            {
                // Admit a ticket once. A retry must validate ownership, state and
                // reach again without consuming a second sequence number.
                if (!protocol::IsNewer(input.Ticket, peer.Last))
                    continue;
                peer.Last = input.Ticket;
                if (peer.Pending || peer.Held)
                {
                    Send(slot, { Exchange::Reject, input.Ticket, {} });
                    continue;
                }
                peer.WaitUntil = clock + 500;
                if (drawing(input))
                {
                    peer.Pending = input;
                    continue;
                }
                Request(slot, input);
                continue;
            }
            if (peer.Pending && peer.Pending->Ticket == input.Ticket)
                peer.Pending.reset();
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

    bool WorldItems::Reachable(std::uint8_t slot, const Parcel& item)
    {
        const auto* body = actors.Partner(slot);
        const auto* actor = network.GetPlayer(slot);
        auto* world = black::World::Get();
        if (!body || !actor || !world)
            return false;
        const auto& position = item.Point;
        auto contact = position;
        contact[1] += .08f;
        bool checked = item.Dropped || item.Kind != ItemKind::Weapon;
        const auto test = [&](const Vector& point, float height)
        {
            if (!Transfer::InReach(point, position, body->Diameter, height))
                return false;
            auto from = point;
            from[1] += height * .65f;
            if (sight.Clear(*world, from, contact))
                return true;
            if (checked)
                return false;
            checked = true;
            // The pivot of a placed weapon can sit inside its support. The
            // launcher in Tivliz is 9.8 cm below the top of the cable reel.
            // Find the exposed top directly above the pivot, then trace to
            // it from the player. Never shorten a trace through a wall.
            auto above = position;
            above[1] += .16f;
            black::WorldHit top{};
            if (sight.Clear(*world, above, position, &top) || top.Entity || top.Sector < 0 || !(top.Normal[1] >= .6f) ||
                !(top.Point[1] >= contact[1] && top.Point[1] < above[1]))
                return false;
            contact[1] = top.Point[1] + .02f;
            return sight.Clear(*world, from, contact);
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
        peer.Pending.reset();
        peer.Plan.reset();
        peer.Replacement.reset();
        peer.Held.reset();
    }

    void WorldItems::Request(std::uint8_t slot, const ItemInput& input)
    {
        auto& peer = peers[slot];
        const auto reject = [&]
        {
            Send(slot, { Exchange::Reject, input.Ticket, {} });
        };
        const auto* actor = network.GetPlayer(slot);
        if (!actor || !actor->Playing || actor->Down || peer.Held || peer.Unit != unit || network.GetSampleAge(slot) > 500)
            return reject();

        auto& manager = **black::PickupManager::Current;
        const auto reserve = [&](Parcel& drop)
        {
            if (clock < peer.WaitUntil && WaitForSlot(drop))
            {
                peer.Pending = input;
                return false;
            }
            drop.Key = ++serial;
            if (Place(drop, true, actor))
                return true;
            reject();
            return false;
        };
        const bool offer = input.Verb == ItemAction::Drop;
        Parcel item = { input.Key, {}, 0, static_cast<ItemKind>(input.Category), input.Variant, unit, slot, input.Verb != ItemAction::Take };
        if (offer)
        {
            const auto cost = armory.Offer(slot, item);
            if (!cost)
                return reject();
            item.Amount = cost->Amount;
            if (!reserve(item))
                return;
        }
        else
        {
            const auto index = Locate(item);
            if (index)
            {
                const auto* contact = PickupPool::Find(manager, *index);
                if (!contact)
                    return reject();
                const auto authoritative = Identify(*contact);
                if (!authoritative || !authoritative->Same(item))
                    return reject();
                const auto& placed = ground[*index];
                if (placed && (placed->Reserved || (placed->ReleasedBy == peer.Identity && (placed->Donor || clock < placed->Locked))))
                    return reject();
                item = *authoritative;
            }
            else
            {
                const auto* retainedItem = Shares(item);
                if (!retainedItem || retainedItem->Portion(PickupShare::Host))
                    return reject();
                item = retainedItem->Source();
            }
            if (!Reachable(slot, item))
                return reject();
            const auto portion = Portion(item, network.GetMember(slot));
            if (!portion)
                return reject();
            if (!Shares(item))
                for (const auto& other : peers)
                    if (other.Held && other.Held->Item.Same(item))
                        return reject();
            item = *portion;
            if (item.Kind == ItemKind::Kit && item.Variant)
            {
                if (!injuries.Injured(slot))
                    return reject();
            }
            else
            {
                const auto plan = armory.Plan(slot, item);
                if (!plan || (item.Kind == ItemKind::Kit && !injuries.CanCarryKit(slot)))
                    return reject();
                if (plan->Replace)
                {
                    const auto& gun = *plan->Replace;
                    const auto variant = gun.Variant(manager);
                    if (variant < 0 || variant > 255)
                        return reject();
                    Parcel old = { 0, {}, gun.Amount, gun.Kind, static_cast<std::uint8_t>(variant), unit, slot, true };
                    if (!reserve(old))
                        return;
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
        if (peer.Held->Action == Exchange::Offer)
        {
            if (!index)
                return false;
            auto& placed = ground[*index];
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
            auto* share = Shares(item);
            if (!index && (!share || share->Portion(PickupShare::Host)))
                return false;
            const auto member = network.GetMember(slot);
            const auto unclaimed = item.Dropped && item.Kind == ItemKind::Ammo && peer.Plan ? peer.Plan->Left : std::uint16_t{};
            if (share)
            {
                const auto portion = share->Portion(member);
                if (!portion || portion->Amount != item.Amount || (unclaimed && unclaimed >= item.Amount))
                    return false;
            }
            auto* placed = index && ground[*index] ? &*ground[*index] : nullptr;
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
            if (share)
            {
                share->Consume(member, unclaimed);
                if (const auto left = share->Portion(member))
                    Send(slot, { Exchange::Place, 0, *left });
                else
                    Send(slot, { Exchange::Remove, 0, item });
            }
            else if (placed && unclaimed)
            {
                placed->Item.Amount = unclaimed;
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
