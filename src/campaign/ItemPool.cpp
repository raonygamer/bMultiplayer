#include <multiplayer/campaign/WorldItems.hpp>

#include <foundry/black/UnitFile.hpp>
#include <foundry/fixes/PickupPool.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace multiplayer::campaign
{
    using foundry::fixes::PickupPool;

    namespace
    {
        /// Collect the positions relevant to this machine's slot decisions.
        struct Squad
        {
            /// @param network The server must cover the whole squad. A guest needs its local view.
            explicit Squad(const API& network) noexcept
            {
                const auto room = network.GetRoom();
                for (std::uint8_t slot = 0; slot < Capacity; ++slot)
                    if (const auto* player = network.GetPlayer(slot); (room.Mode == Role::Host || slot == room.Local) &&
                                                                      player && player->Ready && player->InMission && !player->Joining)
                        Feet[Count++] = player->Feet;
            }

            /// @param point Authoritative item centre.
            /// @return Squared distance in metres to the nearest human.
            float Distance(const Vector& point) const noexcept
            {
                float nearest = std::numeric_limits<float>::max();
                for (std::size_t i = 0; i < Count; ++i)
                {
                    const float x = point[0] - Feet[i][0];
                    const float y = point[1] - Feet[i][1];
                    const float z = point[2] - Feet[i][2];
                    const float distance = x * x + y * y + z * z;
                    if (!std::isfinite(distance))
                        return 0;
                    nearest = std::min(nearest, distance);
                }
                return nearest;
            }

            std::array<Vector, Capacity> Feet; ///< Loaded characters only.
            std::size_t Count = 0;             ///< Number of positions.
        };

        /// @param world Mission owning the pool.
        /// @param pickup Static pickup that may have survived its unit.
        /// @return True only after both streaming slots have settled without its script.
        bool Expired(const black::World& world, const black::Pickup& pickup) noexcept
        {
            if (world.Transition || world.Unit <= 1 || !world.Definition || !world.Slots[world.GetSlot()].Active ||
                pickup.Flags != 4 || pickup.Physics || pickup.Object.LinkCount || pickup.Kind == 3 || pickup.Kind > 4)
                return false;
            for (const auto& slot : world.Slots)
            {
                if (!slot.IsSettled())
                    return false;
                if (slot.Resident < 1)
                    continue;
                const auto script = slot.Stage ? slot.Stage->Spawn : nullptr;
                if (!script || !script->Records)
                    return false;
                const std::span records(script->Records.Get(), script->Count);
                if (std::ranges::find(records, pickup.Object.Key, &black::ScriptRecord::Key) != records.end())
                    return false;
            }
            return true;
        }
    }

    bool WorldItems::WaitForSlot(const Parcel& item)
    {
        auto& manager = **black::PickupManager::Current;
        const auto space = Supplies::Availability(manager);
        return space == Supplies::Space::Retiring || (space == Supplies::Space::Full && Supplies::Valid(manager, item) && Park());
    }

    bool WorldItems::InUse(const Parcel& item) const noexcept
    {
        if (request && request->Item.Same(item))
            return true;
        return std::ranges::any_of(peers, [&](const Peer& peer)
        {
            return (peer.Held && peer.Held->Item.Same(item)) || (peer.Pending && peer.Pending->Key == item.Key);
        });
    }

    bool WorldItems::Defer(const Placed& placed)
    {
        // A guest can receive both the active pool and shares already taken
        // by the host. The host keeps at most one additional pool in reserve.
        const auto limit = network.GetRoom().Mode == Role::Guest ? ground.size() * 2 : ground.size();
        if (waiting.size() >= limit || std::ranges::any_of(waiting, [&](const Placed& pending)
        {
            return pending.Item.Same(placed.Item);
        }))
            return false;
        waiting.push_back(placed);
        nextPlacement = 0;
        return true;
    }

    bool WorldItems::Park()
    {
        const auto* world = black::World::Get();
        if (!world || world->Transition || world->LoadState != black::UnitSlot::Ready)
            return false;
        auto& manager = **black::PickupManager::Current;
        const Squad squad(network);
        if (!squad.Count)
            return false;
        const bool hosting = network.GetRoom().Mode == Role::Host;
        // Restore at four metres and keep a two metre gap so standing beside
        // a busy pickup pile cannot alternate two items every update.
        float farthest = 6.f * 6.f;
        std::optional<std::size_t> candidate;
        for (std::size_t i = 0; i < ground.size(); ++i)
        {
            const auto& placed = ground[i];
            auto* current = PickupPool::Find(manager, i);
            if (!current)
                continue;
            auto& pickup = *current;
            if (!pickup.Active || pickup.Removing || (pickup.Flags & 8) || manager.Nearest.Get() == &pickup)
                continue;
            if (!placed)
            {
                const auto item = Identify(pickup);
                if (!item || item->Dropped || squad.Distance(item->Point) <= 6.f * 6.f || InUse(*item) || !Expired(*world, pickup))
                    continue;
                // Removal otherwise dispatches the collection links through
                // storage which now belongs to a different stage (0x1E4643).
                pickup.OnCollect = nullptr;
                Erase(i);
                return !PickupPool::Find(manager, i);
            }
            if (placed->Reserved || !placed->Matches(pickup) || placed->Moving || placed->Donor || clock < placed->Locked)
                continue;
            const auto& item = placed->Item;
            const float distance = squad.Distance(item.Point);
            if (distance <= farthest || InUse(item) || (hosting && Shares(item)) || !Supplies::Valid(manager, item))
                continue;
            farthest = distance;
            candidate = i;
        }
        if (!candidate)
            return false;

        // Keep the parcel's original identity, position, orientation and contents.
        // Only BLACK can release the native slot and its physics registration.
        const auto placed = *ground[*candidate];
        if (!Defer(placed))
            return false;
        Erase(*candidate);
        if (const auto* current = PickupPool::Find(manager, *candidate); current && placed.Matches(*current))
        {
            waiting.pop_back();
            Bind(*candidate, placed);
            return false;
        }
        if (hosting)
            Publish(Exchange::Remove, placed.Item);
        return true;
    }

    void WorldItems::Restock()
    {
        nextPlacement = clock + 250;
        auto& manager = **black::PickupManager::Current;
        const Squad squad(network);
        if (!squad.Count)
            return;
        float nearest = std::numeric_limits<float>::max();
        auto candidate = waiting.size();
        for (std::size_t i = 0; i < waiting.size(); ++i)
        {
            const auto& item = waiting[i].Item;
            const float distance = squad.Distance(item.Point);
            if (distance < nearest && item.Available(unit) && Supplies::Valid(manager, item))
            {
                candidate = i;
                nearest = distance;
            }
        }
        if (candidate == waiting.size())
            return;
        const auto space = Supplies::Availability(manager);
        if (space != Supplies::Space::Ready)
        {
            if (space == Supplies::Space::Retiring || (nearest <= 4.f * 4.f && Park()))
                nextPlacement = 0;
            return;
        }
        // Place can displace a stale binding and append to waiting.
        auto item = waiting[candidate].Item;
        if (!Place(item, false))
            return;
        if (const auto index = Locate(item))
        {
            const auto& saved = waiting[candidate];
            ground[*index]->Secondary = saved.Secondary;
            if (saved.SpawnFrame)
            {
                ground[*index]->ReleasedBy = saved.ReleasedBy;
                ground[*index]->Donor = saved.Donor;
                ground[*index]->Locked = saved.Locked;
            }
        }
        waiting.erase(waiting.begin() + static_cast<std::ptrdiff_t>(candidate));
        nextPlacement = 0;
        if (network.GetRoom().Mode != Role::Host)
            return;
        Publish(Exchange::Place, item);
        if (item.Basis != PackedBasis{})
            Publish(Exchange::Move, item);
    }
}
