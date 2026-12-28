#include <multiplayer/campaign/WorldItems.hpp>

#include <foundry/black/Weapon.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using black::PickupManager;
    using black::World;

    void WorldItems::Prepare(const Player& player)
    {
        const auto owner = network.GetParticipant(0);
        ready = player.Ready && player.InMission && !player.Joining && player.Unit && owner;
        if (player.Load == load && owner == host && (!ready || level == player.Level))
            return;
        // The title keeps the same pickup pool across readmission. Retire only
        // the previous guest replicas before the host sends its current list.
        if (host && owner != host && network.GetRoom().Mode == Role::Guest && player.Ready && player.InMission &&
            player.Load == load && player.Level == level && *PickupManager::Current)
        {
            for (const auto& placed : ground)
            {
                if (!placed)
                    continue;
                const auto item = placed->Item;
                Remove(item);
            }
        }
        host = owner;
        level = player.Level;
        load = player.Load;
        unit = 0;
        serial = sequence = 0;
        for (auto& peer : peers)
            peer = {};
        ground = {};
        mission.clear();
        loose.clear();
        retained.clear();
        taken.clear();
        waiting.clear();
        nextPlacement = 0;
        request.reset();
        selection.reset();
        synced = exchanging = removing = granting = false;
        clear = 0;
        rounds = 0;
    }

    void WorldItems::Displace(std::size_t index)
    {
        auto& placed = ground[index];
        if (!placed)
            return;
        if (network.GetRoom().Mode == Role::Host)
        {
            if (!placed->Reserved)
                Publish(Exchange::Remove, placed->Item);
            loose.erase(placed->Item.Key);
        }
        else if (waiting.size() < ground.size() && std::ranges::none_of(waiting, [&](const Parcel& pending)
        {
            return pending.Same(placed->Item);
        }))
            waiting.push_back(placed->Item);
        placed.reset();
        nextPlacement = 0;
    }

    void WorldItems::Update(const Player& player, std::uint64_t now)
    {
        clock = now;
        if (!Enabled())
            return;
        const auto room = network.GetRoom();
        if (unit != player.Unit)
        {
            unit = player.Unit;
            for (const auto& entry : taken)
                Remove(entry);
            nextPlacement = 0;
        }
        for (std::uint8_t i = 1; room.Mode == Role::Host && i < Capacity; ++i)
        {
            const auto identity = network.GetParticipant(i);
            const auto* sample = network.GetSample(i);
            auto& peer = peers[i];
            if (identity != peer.Identity || (sample && sample->Ready && sample->Load != peer.Load))
            {
                Cancel(i);
                peer = {};
                peer.Identity = identity;
                peer.Load = sample ? sample->Load : 0;
            }
            if (peer.Held && (now >= peer.Expires || !sample || sample->Down || sample->Joining))
            {
                const auto ticket = peer.Held->Ticket;
                Cancel(i);
                Send(i, { Exchange::Reject, ticket, {} });
            }
            if (!identity || !sample || !sample->Ready || sample->Joining || sample->Level != level)
                continue;
            Service(i, *sample);
            for (unsigned sent = 0; sent < 6 && !peer.Outbox.empty(); ++sent)
            {
                if (!events.SendTo(i, peer.Outbox.front().Encode()))
                    break;
                peer.Outbox.pop_front();
            }
        }
        auto& manager = **PickupManager::Current;
        for (std::size_t i = 0; i < ground.size(); ++i)
        {
            auto& pickup = manager.Items[i];
            if (ground[i] && (!manager.Occupied[i] || !ground[i]->Matches(pickup)))
                Displace(i);
            if (!ground[i])
            {
                // BLACK creates additional ammunition and health independently
                // of DropWeapon. These pool objects have no mission script key.
                if (manager.Occupied[i] && pickup.Active && !pickup.Removing && !pickup.Object.ID() && pickup.Kind != 3 && pickup.Kind <= 4)
                {
                    if (room.Mode == Role::Host)
                        Track(i, Unassigned);
                    else
                        Erase(i);
                }
                continue;
            }
            auto& donor = ground[i]->Donor;
            if (donor)
            {
                const auto* holder = network.GetSample(ground[i]->Item.Owner);
                if (!holder || network.GetParticipant(ground[i]->Item.Owner) != ground[i]->ReleasedBy)
                    donor.reset();
                else
                {
                    const float x = holder->Feet[0] - (*donor)[0];
                    const float z = holder->Feet[2] - (*donor)[1];
                    if (x * x + z * z > .25f * .25f)
                        donor.reset();
                }
            }
            if (room.Mode == Role::Host)
                Observe(*ground[i], pickup);
            else if (ground[i]->Moving)
                Follow(*ground[i], pickup);
        }
        if (room.Mode == Role::Host)
        {
            if (!waiting.empty() && !selection && now >= nextPlacement)
                Restock();
        }
        else if (!waiting.empty() && now >= nextPlacement)
        {
            // Native mission pickups can free slots without a tracked drop changing.
            nextPlacement = now + 250;
            std::erase_if(waiting, [&](Parcel parcel)
            {
                return parcel.Available(unit) && std::ranges::contains(manager.Occupied, 0) && Place(parcel, false);
            });
        }
        // BLACK continues to run contacts during a fall. Retire the local
        // ticket before dispatching replies so teammates can use the item.
        if (player.Down)
        {
            if (request)
                Finish(false);
            else if (selection)
            {
                selection.reset();
                Report("DROP CANCELLED");
            }
            return;
        }
        if (request && now >= until)
            Finish(false);
        if (!player.Playing)
            return;
        if (selection && !request)
        {
            if (now > until)
            {
                selection.reset();
                Report("DROP CANCELLED");
            }
            else if (!World::Get()->Local.Carried.Busy && World::Get()->Local.Carried.State == black::Inventory::Activity::None)
                Deposit();
        }
    }

    std::string_view WorldItems::Status() const noexcept
    {
        if (selection)
            return request ? "WAITING FOR HOST" : "SWITCHING WEAPON";
        return clock < clear ? status : std::string_view{};
    }

    void WorldItems::Report(std::string_view text) noexcept
    {
        status = text;
        clear = clock + 1700;
    }

    void WorldItems::Drop(Item item)
    {
        if (!Enabled() || (request && !request->Automatic()) || selection || (network.GetRoom().Mode == Role::Guest && !synced))
            return Report("WAITING FOR HOST");
        auto& body = World::Get()->Local;
        auto& carried = body.Carried;
        const auto valid = Supplies::Select(body, item);
        if (!valid)
        {
            if (item.Kind == ItemKind::Weapon)
                return Report("KEEP ONE WEAPON EQUIPPED");
            if (item.Kind == ItemKind::Suppressor)
                return Report("DETACH SUPPRESSOR FIRST");
            return Report("ITEM UNAVAILABLE");
        }
        const bool draw = valid->Kind == ItemKind::Weapon && valid->Equipped;
        if (draw)
        {
            // BLACK animates a draw using the other of its two first-person controllers.
            // A slot provider keeps the next weapon in that position.
            const auto slots = carried.GetSlots();
            if (carried.Slot < 0 || carried.Slot > 1 || slots.size() < 2 || !slots[1u - static_cast<unsigned>(carried.Slot)])
                return Report("NO WEAPON TO SWITCH TO");
        }
        if (request)
            Finish(false);
        selection = valid;
        until = clock + 6000;
        if (!draw)
            return Deposit();
        carried.State = black::Inventory::Activity::Switching;
        carried.Busy = 1;
        carried.Delay = 0;
    }

    void WorldItems::Deposit()
    {
        auto& world = *World::Get();
        const auto room = network.GetRoom();
        const auto* local = network.GetSample(room.Local);
        const auto held = Supplies::Select(world.Local, *selection);
        const auto variant = held ? held->Variant(**PickupManager::Current) : -1;
        if (!local || !held || (held->Kind == ItemKind::Weapon && held->Equipped) || variant < 0)
        {
            selection.reset();
            return Report("DROP CANCELLED");
        }
        selection = held;
        Parcel item{ 0, {}, held->Amount, held->Kind, static_cast<std::uint8_t>(variant), unit, room.Local, true };
        if (room.Mode == Role::Guest)
        {
            return Begin(Exchange::Offer, item);
        }
        if (WaitForSlot(item))
            return;
        item.Key = ++serial;
        selection.reset();
        if (!Place(item, false, local))
            return Report("NO SPACE FOR DROP");
        if (!Supplies::Give(world.Local, *held))
        {
            Remove(item);
            return Report("DROP CANCELLED");
        }
        Publish(Exchange::Place, item);
        Report("DROPPED");
    }
}
