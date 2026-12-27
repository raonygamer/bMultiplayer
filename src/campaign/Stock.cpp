#include <multiplayer/campaign/Stock.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    void Stock::SetSecondary(unsigned weapon, std::uint32_t reserve) noexcept
    {
        if (weapon < weapons.size() && weapons[weapon])
            secondary[weapon] = reserve;
    }

    bool Stock::FireSecondary(unsigned weapon) noexcept
    {
        if (weapon >= weapons.size() || !weapons[weapon] || !secondary[weapon])
            return false;
        --secondary[weapon];
        return true;
    }

    void Stock::Observe(const ServerRules& rules) noexcept
    {
        exclusive &= rules.Exclusive;
    }

    void Stock::Credit(Item item, unsigned pool) noexcept
    {
        switch (item.Kind)
        {
        case ItemKind::Kit:
            if (!item.ID)
                packs = std::min(packs + item.Amount, 65535u);
            return;
        case ItemKind::Ammo:
            pool = item.ID;
            break;
        case ItemKind::Suppressor:
            if (item.ID < suppressors.size())
                suppressors[item.ID] = true;
            return;
        case ItemKind::Weapon:
            if (item.ID >= weapons.size() || weapons[item.ID])
                return;
            weapons[item.ID] = true;
            break;
        default:
            return;
        }
        if (pool < rounds.size())
            rounds[pool] = std::min(rounds[pool] + item.Amount, 65535u);
    }

    bool Stock::Has(Item item, unsigned pool, const ServerRules& rules) const noexcept
    {
        const auto tracked = exclusive & rules.Exclusive;
        switch (item.Kind)
        {
        case ItemKind::Kit:
            return !item.ID && item.Amount == 1 && (!(tracked & ServerRules::Health) || packs);
        case ItemKind::Suppressor:
            return item.ID < suppressors.size() && item.Amount == 1 && (!(tracked & ServerRules::Attachments) || suppressors[item.ID]);
        case ItemKind::Weapon:
            if (item.ID >= weapons.size() || ((tracked & ServerRules::Weapons) && !weapons[item.ID]))
                return false;
            if (!item.Amount)
                return true;
            break;
        case ItemKind::Ammo:
            if (!item.Amount)
                return false;
            pool = item.ID;
            break;
        default:
            return false;
        }
        // A non-exclusive gun can introduce rounds into its shared ammunition pool.
        constexpr auto counted = ServerRules::Ammo | ServerRules::Weapons;
        return pool < rounds.size() && ((tracked & counted) != counted || rounds[pool] >= item.Amount);
    }

    void Stock::Refill(unsigned pool, unsigned minimum) noexcept
    {
        if (pool < rounds.size() && minimum <= 65535)
            rounds[pool] = std::max(rounds[pool], minimum);
    }

    bool Stock::Spend(Item item, unsigned pool, const ServerRules& rules) noexcept
    {
        if (!Has(item, pool, rules))
            return false;
        switch (item.Kind)
        {
        case ItemKind::Kit:
            if (packs)
                --packs;
            return true;
        case ItemKind::Suppressor:
            suppressors[item.ID] = false;
            return true;
        case ItemKind::Weapon:
            weapons[item.ID] = false;
            secondary[item.ID] = 0;
            break;
        case ItemKind::Ammo:
            pool = item.ID;
            break;
        }
        if (pool < rounds.size())
            rounds[pool] -= std::min(rounds[pool], unsigned(item.Amount));
        return true;
    }
}
