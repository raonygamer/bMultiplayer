#include <multiplayer/campaign/WorldItems.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace multiplayer::campaign
{
    namespace
    {
        /// Collect the server's feet once per pressure decision, including downed players.
        struct Squad
        {
            /// @param network Current server seats. The dedicated anchor has no player.
            explicit Squad(const API& network) noexcept
            {
                for (std::uint8_t slot = 0; slot < Capacity; ++slot)
                    if (const auto* player = network.GetPlayer(slot); player && player->Ready && player->InMission && !player->Joining)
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

    }

    bool WorldItems::WaitForSlot(const Parcel& item)
    {
        const auto& manager = **black::PickupManager::Current;
        const auto space = Supplies::Availability(manager);
        return space == Supplies::Space::Retiring || (space == Supplies::Space::Full && Supplies::Valid(manager, item) && Park());
    }

    bool WorldItems::Park()
    {
        if (waiting.size() >= ground.size())
            return false;
        const auto& manager = **black::PickupManager::Current;
        const Squad squad(network);
        if (!squad.Count)
            return false;
        // Restore at four metres and keep a two metre gap so standing beside
        // a busy pickup pile cannot alternate two items every update.
        float farthest = 6.f * 6.f;
        std::optional<std::size_t> candidate;
        for (std::size_t i = 0; i < ground.size(); ++i)
        {
            const auto& placed = ground[i];
            const auto& pickup = manager.Items[i];
            if (!placed || placed->Reserved || placed->Secondary || placed->Item.Owner != Unassigned ||
                !manager.Occupied[i] || !placed->Matches(pickup) || (pickup.Flags & 8) || manager.Nearest.Get() == &pickup)
                continue;
            const auto& item = placed->Item;
            const float distance = squad.Distance(item.Point);
            if (distance <= farthest || Shares(item) || !Supplies::Valid(manager, item))
                continue;
            if (std::ranges::any_of(peers, [&](const Peer& peer)
            {
                return (peer.Held && peer.Held->Item.Same(item)) || (peer.Pending && peer.Pending->Key == item.Key);
            }))
                continue;
            farthest = distance;
            candidate = i;
        }
        if (!candidate)
            return false;

        // Keep the parcel's original identity, position, orientation and contents.
        // Only BLACK can release the native slot and its physics registration.
        const auto placed = *ground[*candidate];
        const auto& item = placed.Item;
        Erase(*candidate);
        if (manager.Occupied[*candidate] && placed.Matches(manager.Items[*candidate]))
        {
            ground[*candidate] = placed;
            return false;
        }
        waiting.push_back(item);
        Publish(Exchange::Remove, item);
        nextPlacement = clock + 250;
        return true;
    }

    void WorldItems::Restock()
    {
        nextPlacement = clock + 250;
        const auto& manager = **black::PickupManager::Current;
        const Squad squad(network);
        if (!squad.Count)
            return;
        float nearest = std::numeric_limits<float>::max();
        auto candidate = waiting.end();
        for (auto it = waiting.begin(); it != waiting.end(); ++it)
        {
            const float distance = squad.Distance(it->Point);
            if (distance < nearest && it->Available(unit) && Supplies::Valid(manager, *it))
            {
                candidate = it;
                nearest = distance;
            }
        }
        if (candidate == waiting.end())
            return;
        const auto space = Supplies::Availability(manager);
        if (space != Supplies::Space::Ready)
        {
            if (space == Supplies::Space::Full && nearest <= 4.f * 4.f)
                Park();
            return;
        }
        auto item = *candidate;
        if (!Place(item, false))
            return;
        waiting.erase(candidate);
        Publish(Exchange::Place, item);
        if (item.Basis != PackedBasis{})
            Publish(Exchange::Move, item);
    }
}
