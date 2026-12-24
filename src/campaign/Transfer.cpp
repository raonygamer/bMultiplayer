#include <multiplayer/campaign/Transfer.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    Event Transfer::Encode() const noexcept
    {
        Event record(Operation::Item);
        auto& data = record.Data;
        data[7] = static_cast<std::uint8_t>(Action);
        protocol::Write(data, 10, Item.Key);
        for (unsigned i = 0; i < Item.Point.size(); ++i)
            protocol::Write(data, 18 + i * 4, Item.Point[i]);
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
        if (message.Type() != Operation::Item || !data[7] || data[7] > static_cast<unsigned>(Exchange::Synced) ||
            data[36] > 4 || data[36] == 3 || (data[39] >= Capacity && data[39] != Unassigned) || data[40] > 1 || data[41])
            return {};
        Transfer result;
        result.Action = static_cast<Exchange>(data[7]);
        result.Ticket = protocol::Read<std::uint32_t>(data, 30);
        auto& item = result.Item;
        item.Key = message.ID();
        for (unsigned i = 0; i < item.Point.size(); ++i)
            item.Point[i] = protocol::Read<float>(data, 18 + i * 4);
        if (!std::ranges::all_of(item.Point, [](float v)
        {
            return std::isfinite(v) && std::abs(v) < 100000.f;
        }))
            return {};
        item.Kind = static_cast<ItemKind>(data[36]);
        item.Amount = protocol::Read<std::uint16_t>(data, 34);
        item.Variant = data[37];
        item.Unit = data[38];
        item.Owner = data[39];
        item.Dropped = data[40] != 0;
        return result;
    }
}
