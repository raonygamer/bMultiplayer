#pragma once

#include <foundry/black/UnitProp.hpp>

#include <bit>

namespace multiplayer::campaign::placements
{
    using black::GPointer;
    using black::UnitProp;

    /// @tparam Prop Type in the resident array.
    /// @param object Server placement just released.
    /// @param pool Resident array.
    /// @param count Number of placements.
    /// @return Its stable index in the file or -1 for debris.
    template <typename Prop>
    int Index(const UnitProp& object, GPointer<Prop> pool, int count)
    {
        if (!pool || count <= 0)
            return -1;
        const auto offset = GPointer<const UnitProp>::Of(&object).GetAddress() - pool.GetAddress();
        if (offset % sizeof(Prop) || offset / sizeof(Prop) >= static_cast<unsigned>(count))
            return -1;
        return static_cast<int>(offset / sizeof(Prop));
    }

    /// @param object A placement in a live unit.
    /// @return Stable file identity even after the runtime key has been cleared.
    inline std::uint64_t Name(const UnitProp& object)
    {
        if (object.Placement)
            return (static_cast<std::uint64_t>(object.Placement->Keys[3]) << 32) | object.Placement->Keys[2];
        return std::bit_cast<std::uint64_t>(object.Key);
    }

    /// @tparam Prop Kind of placed object.
    /// @param pool Resident array.
    /// @param count Entries available.
    /// @param id Stable placement identity.
    /// @param hint Optional index cache, revalidated on every use.
    /// @return Live pointer for the duration of this operation only.
    template <typename Prop>
    GPointer<Prop> Find(GPointer<Prop> pool, int count, std::uint64_t id, int* hint = nullptr)
    {
        if (!pool)
            return {};
        if (hint && *hint >= 0 && *hint < count && Name(pool[*hint].Object) == id)
            return GPointer<Prop>::Of(&pool[*hint]);
        for (int i = 0; i < count; ++i)
            if (Name(pool[i].Object) == id)
            {
                if (hint)
                    *hint = i;
                return GPointer<Prop>::Of(&pool[i]);
            }
        return {};
    }
}
