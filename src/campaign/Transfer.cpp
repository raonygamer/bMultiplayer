#include <multiplayer/campaign/Transfer.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    Release Release::From(const Player& player, ItemKind kind) noexcept
    {
        const auto& view = player.View;
        float x = view[2][0], z = view[2][2];
        if (std::hypot(x, z) < .05f)
        {
            x = -view[0][2];
            z = view[0][0];
        }
        const float length = std::hypot(x, z);
        if (length > .001f)
        {
            x /= length;
            z /= length;
        }
        else
        {
            x = 0.f;
            z = 1.f;
        }
        const auto& feet = player.Feet;
        const float height = view[3][1] - feet[1] - .32f;
        const float chest = player.Stance & Player::Crouched ? std::clamp(height, .65f, .9f) : std::clamp(height, 1.05f, 1.32f);
        const float lift = .48f + .88f * std::clamp(view[2][1], -.68f, .82f);
        // Let a gun roll onto its broad face instead of balancing on its magazine.
        const float tumble = kind == ItemKind::Weapon ? .55f : 4.1f;
        const float roll = kind == ItemKind::Weapon ? 2.75f : 0.f;
        return {
            { feet[0] + .44f * x, feet[1] + chest, feet[2] + .44f * z },
            { x, 0, z },
            { 1.85f * x, lift, 1.85f * z },
            { tumble * z + roll * x, 1.25f, -tumble * x + roll * z }
        };
    }

    bool Transfer::Allows(std::uint8_t source) const noexcept
    {
        if (source >= Capacity)
            return false;
        switch (Action)
        {
        case Exchange::Ready:
            return source && !Ticket;
        case Exchange::Offer:
        case Exchange::Swap:
            return source && Item.Owner == source && !Item.Key && Item.Dropped && Item.Unit &&
                   (Action == Exchange::Offer || Item.Kind == ItemKind::Weapon);
        case Exchange::Claim:
        case Exchange::Commit:
            return source && Item.Key && Item.Unit;
        case Exchange::Cancel:
            return source != 0;
        case Exchange::Grant:
            return !source && Item.Key && Item.Unit;
        case Exchange::Reject:
            return !source;
        case Exchange::Place:
            return !source && !Ticket && Item.Key && Item.Dropped && Item.Unit;
        case Exchange::Remove:
        case Exchange::Move:
            return !source && !Ticket && Item.Key;
        case Exchange::Synced:
            return !source && !Ticket;
        }
        return false;
    }

    bool Transfer::Accepts(const Transfer& receipt) const noexcept
    {
        const auto& item = receipt.Item;
        if ((Action != Exchange::Offer && Action != Exchange::Claim) || receipt.Action != Exchange::Commit ||
            Ticket != receipt.Ticket || !Item.Same(item) || Item.Owner != item.Owner || Item.Unit != item.Unit)
            return false;
        if (Action == Exchange::Claim && Item.Dropped && Item.Kind == ItemKind::Ammo)
            return item.Amount < Item.Amount;
        return item.Amount == Item.Amount;
    }

    Event Transfer::Encode() const noexcept
    {
        Event record(Operation::Item);
        auto& data = record.Data;
        data[7] = static_cast<std::uint8_t>(Action);
        protocol::Write(data, 10, Item.Key);
        for (unsigned i = 0; i < Item.Point.size(); ++i)
            protocol::Write(data, 18 + i * 4, Item.Point[i]);
        if (Action == Exchange::Move)
        {
            protocol::Write(data, 30, Item.Basis);
            return record;
        }
        protocol::Write(data, 30, Ticket);
        protocol::Write(data, 34, Item.Amount);
        data[36] = static_cast<std::uint8_t>(Item.Kind);
        data[37] = Item.Variant;
        data[38] = Item.Unit;
        data[39] = Item.Owner;
        data[40] = Item.Dropped;
        return record;
    }

    std::optional<Transfer> Transfer::Decode(const Event& message) noexcept
    {
        const auto& data = message.Data;
        if (message.Type() != Operation::Item || !data[7] || data[7] > static_cast<unsigned>(Exchange::Move))
            return {};
        Transfer result;
        result.Action = static_cast<Exchange>(data[7]);
        auto& item = result.Item;
        item.Key = message.ID();
        for (unsigned i = 0; i < item.Point.size(); ++i)
            item.Point[i] = protocol::Read<float>(data, 18 + i * 4);
        if (!std::ranges::all_of(item.Point, [](float v)
        {
            return std::isfinite(v) && std::abs(v) < 100000.f;
        }))
            return {};
        if (result.Action == Exchange::Move)
        {
            item.Dropped = true;
            item.Basis = protocol::Read<PackedBasis>(data, 30);
            Joint check;
            if (!item.Key || !item.Basis.Decode(check))
                return {};
            return result;
        }
        if (data[36] > 4 || data[36] == 3 || (data[39] >= Capacity && data[39] != Unassigned) || data[40] > 1 || data[41])
            return {};
        result.Ticket = protocol::Read<std::uint32_t>(data, 30);
        item.Kind = static_cast<ItemKind>(data[36]);
        item.Amount = protocol::Read<std::uint16_t>(data, 34);
        item.Variant = data[37];
        item.Unit = data[38];
        item.Owner = data[39];
        item.Dropped = data[40] != 0;
        return result;
    }
}
