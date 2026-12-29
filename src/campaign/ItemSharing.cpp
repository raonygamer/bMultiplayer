#include <multiplayer/campaign/WorldItems.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    PickupShare* WorldItems::Shares(const Parcel& item) noexcept
    {
        auto& balances = item.Dropped ? loose : mission;
        const auto found = balances.find(item.Key);
        return found != balances.end() && found->second.Source().Same(item) ? &found->second : nullptr;
    }

    std::optional<Parcel> WorldItems::Portion(const Parcel& item, Member player)
    {
        if (!player.ID)
            return {};
        if (const auto* share = Shares(item))
            return share->Portion(player);

        // Voluntary transfers and swaps debit a real inventory exactly once.
        // A rule change cannot turn an outstanding exclusive grant into copies.
        if ((item.Dropped && item.Owner != Unassigned) || settings.Get()->IsExclusive(static_cast<unsigned>(item.Kind)))
            return item;
        if (std::ranges::any_of(peers, [&](const Peer& peer)
        {
            return peer.Held && peer.Held->Item.Same(item);
        }))
            return {};
        auto& balances = item.Dropped ? loose : mission;
        if (balances.size() >= (item.Dropped ? ground.size() * 2 : 2048))
            return {};
        const auto [entry, created] = balances.try_emplace(item.Key, item);
        if (!created)
            return {};
        return entry->second.Portion(player);
    }

    void WorldItems::Retain(const Parcel& item)
    {
        // The host no longer needs a physical object. Other players can
        // collect its last observed contents at the same server-checked point.
        Remember(item);
        if (!item.Dropped)
            return;
        retained.push_back(item.Key);
        if (retained.size() > ground.size())
        {
            const auto oldest = retained.front();
            retained.pop_front();
            const auto prior = loose.find(oldest);
            if (prior != loose.end())
            {
                Publish(Exchange::Remove, prior->second.Source());
                loose.erase(prior);
            }
        }
    }

    void WorldItems::Baseline(std::uint8_t slot)
    {
        const auto player = network.GetMember(slot);
        for (const auto& prior : taken)
            if (!Shares(prior))
                Send(slot, { Exchange::Remove, 0, prior });
        for (const auto& [key, share] : mission)
            if (!share.Portion(player))
                Send(slot, { Exchange::Remove, 0, share.Source() });

        const auto supply = [&](const Parcel& item)
        {
            auto parcel = item;
            if (const auto* share = Shares(item))
            {
                const auto portion = share->Portion(player);
                if (!portion)
                    return;
                parcel = *portion;
            }
            Send(slot, { Exchange::Place, 0, parcel });
            if (parcel.Basis != PackedBasis{})
                Send(slot, { Exchange::Move, 0, parcel });
        };
        for (const auto& placed : ground)
            if (placed && !placed->Reserved)
                supply(placed->Item);
        for (const auto key : retained)
            if (const auto found = loose.find(key); found != loose.end())
                supply(found->second.Source());
        Send(slot, { Exchange::Synced, 0, {} });
    }
}
