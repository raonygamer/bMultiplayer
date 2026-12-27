#include <multiplayer/campaign/Stock.hpp>

#include <foundry/black/Character.hpp>

#include <algorithm>
#include <limits>

namespace multiplayer::campaign
{
    bool Stock::Credit(Item item) noexcept
    {
        const unsigned id = item.ID;
        switch (item.Kind)
        {
        case ItemKind::Kit:
            if (id || !item.Amount || unsigned(packs) + item.Amount > black::Character::HealthPackLimit)
                return false;
            packs = static_cast<std::uint8_t>(packs + item.Amount);
            return true;
        case ItemKind::Ammo:
            if (id >= rounds.size() || !item.Amount || unsigned(rounds[id]) + item.Amount > std::numeric_limits<std::uint16_t>::max())
                return false;
            rounds[id] += item.Amount;
            return true;
        case ItemKind::Suppressor:
            if (id >= suppressors.size() || item.Amount != 1 || suppressors[id])
                return false;
            suppressors[id] = true;
            return true;
        case ItemKind::Weapon:
            if (id >= weapons.size() || weapons[id].Held)
                return false;
            weapons[id] = { .Rounds = item.Amount, .Held = true };
            return true;
        }
        return false;
    }

    bool Stock::Has(Item item) const noexcept
    {
        const unsigned id = item.ID;
        switch (item.Kind)
        {
        case ItemKind::Kit:
            return !id && item.Amount == 1 && packs;
        case ItemKind::Suppressor:
            return id < suppressors.size() && item.Amount == 1 && suppressors[id];
        case ItemKind::Weapon:
            return id < weapons.size() && weapons[id].Held && (!item.Amount || weapons[id].Rounds == item.Amount);
        case ItemKind::Ammo:
            return id < rounds.size() && item.Amount && rounds[id] >= item.Amount;
        }
        return false;
    }

    bool Stock::Spend(Item item) noexcept
    {
        if (!Has(item))
            return false;
        switch (item.Kind)
        {
        case ItemKind::Kit:
            --packs;
            return true;
        case ItemKind::Suppressor:
            suppressors[item.ID] = false;
            return true;
        case ItemKind::Weapon:
            if (weapons[item.ID].Rounds != item.Amount)
                return false;
            weapons[item.ID] = {};
            return true;
        case ItemKind::Ammo:
            rounds[item.ID] -= item.Amount;
            return true;
        }
        return false;
    }

    void Stock::SetSecondary(unsigned weapon, std::uint32_t reserve) noexcept
    {
        if (weapon < weapons.size() && weapons[weapon].Held)
            weapons[weapon].Secondary = reserve;
    }

    bool Stock::Fire(unsigned weapon, bool alternate) noexcept
    {
        if (weapon >= weapons.size() || !weapons[weapon].Held)
            return false;
        auto& gun = weapons[weapon];
        if (alternate)
        {
            if (!gun.Secondary)
                return false;
            --gun.Secondary;
            return true;
        }
        if (!gun.Rounds)
            return false;
        --gun.Rounds;
        return true;
    }

    unsigned Stock::Load(unsigned weapon, unsigned pool, unsigned capacity, unsigned quantity) noexcept
    {
        if (weapon >= weapons.size() || !weapons[weapon].Held || pool >= rounds.size() || capacity > std::numeric_limits<std::uint16_t>::max())
            return 0;
        auto& load = weapons[weapon].Rounds;
        if (load >= capacity)
            return 0;
        const auto amount = static_cast<std::uint16_t>(std::min({ quantity, capacity - load, unsigned(rounds[pool]) }));
        load += amount;
        rounds[pool] -= amount;
        return amount;
    }

    void Stock::Refill(unsigned pool, unsigned minimum) noexcept
    {
        if (pool < rounds.size() && minimum <= std::numeric_limits<std::uint16_t>::max())
            rounds[pool] = std::max(rounds[pool], static_cast<std::uint16_t>(minimum));
    }

    unsigned Stock::Reserve(unsigned pool) const noexcept
    {
        return pool < rounds.size() ? rounds[pool] : 0;
    }

    unsigned Stock::Loaded(unsigned weapon) const noexcept
    {
        return weapon < weapons.size() ? weapons[weapon].Rounds : 0;
    }

    unsigned Stock::Secondary(unsigned weapon) const noexcept
    {
        return weapon < weapons.size() ? weapons[weapon].Secondary : 0;
    }

    unsigned Stock::Count() const noexcept
    {
        return static_cast<unsigned>(std::ranges::count(weapons, true, &Weapon::Held));
    }
}
