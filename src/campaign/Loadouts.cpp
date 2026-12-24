#include <multiplayer/campaign/Loadouts.hpp>

#include <cstring>

namespace multiplayer::campaign
{
    Bytes Loadouts::Encode(std::size_t count) const noexcept
    {
        if (count > Characters.size())
            return {};
        return { reinterpret_cast<const std::uint8_t*>(this), offsetof(Loadouts, Characters) + count * sizeof(Loadout) };
    }

    Loadouts Loadouts::Decode(Bytes data, const Player& host) noexcept
    {
        constexpr auto Start = offsetof(Loadouts, Characters);
        if (data.size() < Start || data.size() > sizeof(Loadouts) || (data.size() - Start) % sizeof(Loadout))
            return {};
        Loadouts result;
        std::memcpy(&result, data.data(), data.size());
        if (result.Revision != 1 || !host.Ready || result.Level != host.Level || result.Unit != host.Unit || result.Load != host.Load)
            return {};
        const auto count = (data.size() - Start) / sizeof(Loadout);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& item = result.Characters[i];
            if (item.Key == Identity{} || IsPartner(item.Key) || item.Generation > 31 || item.Suppressed > 1 || item.Reloading > 1)
                return {};
            for (std::size_t j = 0; j < i; ++j)
                if (result.Characters[j].Key == item.Key)
                    return {};
        }
        return result;
    }

    const Loadout* Loadouts::Find(Identity key, std::uint8_t generation) const noexcept
    {
        for (const auto& item : Characters)
        {
            if (item.Key == Identity{})
                break;
            if (item.Key == key)
                return item.Generation == generation ? &item : nullptr;
        }
        return nullptr;
    }
}
