#include <multiplayer/campaign/PickupShare.hpp>

namespace multiplayer::campaign
{
    PickupShare::PickupShare(const Parcel& source) noexcept :
        original(source)
    {
    }

    std::optional<Parcel> PickupShare::Portion(Member player) const noexcept
    {
        if (!player.ID || (player.Index >= Member::Limit && player != Host))
            return {};
        if (members[player.Index] != player.ID)
            return original;
        if (!left[player.Index])
            return {};
        auto portion = original;
        portion.Amount = left[player.Index];
        return portion;
    }

    bool PickupShare::Consume(Member player, std::uint16_t remaining) noexcept
    {
        const auto available = Portion(player);
        if (!available || (remaining && (!original.Dropped || original.Kind != ItemKind::Ammo || remaining >= available->Amount)))
            return false;
        members[player.Index] = player.ID;
        left[player.Index] = remaining;
        return true;
    }

    void PickupShare::Move(const Parcel& source) noexcept
    {
        if (source.Same(original))
        {
            original.Point = source.Point;
            original.Basis = source.Basis;
        }
    }
}
