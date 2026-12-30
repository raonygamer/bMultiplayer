#include <multiplayer/campaign/Reload.hpp>

#include <limits>

namespace multiplayer::campaign
{
    bool Reload::Begin(unsigned weapon, unsigned pool, unsigned capacity, const WeaponClips& actions, std::uint64_t now, std::optional<float> shotInterval) noexcept
    {
        if (Active() || weapon >= Inventory::WeaponCount || pool >= Inventory::AmmoCount || !capacity ||
            capacity > std::numeric_limits<std::uint16_t>::max())
            return false;
        constexpr double Frame = 1000. / 60.;
        const auto start = static_cast<double>(now);
        const auto& loop = actions.Shells;
        if (!shotInterval && loop.Period > 0.f)
        {
            if (!(loop.Open > 0.f && loop.Close > 0.f && loop.Period >= 1.f && loop.Transfer >= 0.f && loop.Transfer < loop.Period &&
                  loop.Open + loop.Period + loop.Close < 3600.f))
                return false;
            transfer = start + (loop.Open + loop.Transfer) * Frame;
            end = start + (loop.Open + loop.Period + loop.Close) * Frame;
            period = loop.Period * Frame;
        }
        else
        {
            const auto& clip = shotInterval ? actions.Shots[0] : actions.Reload;
            if (!(clip.ReloadFrame >= 0.f && clip.ReloadFrame < clip.Frames && clip.Frames < 3600.f))
                return false;
            // The firing take and its insertion marker run on the same clock.
            // An ordinary magazine change keeps BLACK's 60 Hz choreography.
            const auto duration = shotInterval ? 1000. * clip.ShotDuration(*shotInterval) : clip.Frames * Frame;
            transfer = start + duration * clip.ReloadFrame / clip.Frames;
            end = start + duration;
        }
        gun = weapon;
        ammo = pool;
        limit = capacity;
        return true;
    }

    unsigned Reload::Step(Stock& stock, std::uint64_t now) noexcept
    {
        if (!Active())
            return 0;
        if (!stock.Has({ ItemKind::Weapon, static_cast<std::uint8_t>(gun), 0 }))
        {
            *this = {};
            return 0;
        }
        unsigned total = 0;
        // A slow frame may span several shells. Every repetition must consume
        // one reserved round and cannot run past the magazine limit.
        const auto time = static_cast<double>(now);
        while (transfer < end && time >= transfer)
        {
            const auto moved = stock.Load(gun, ammo, limit, period > 0. ? 1 : limit);
            total += moved;
            if (!moved || interrupted || !period || stock.Loaded(gun) >= limit || !stock.Reserve(ammo))
            {
                transfer = end;
                break;
            }
            transfer += period;
            end += period;
        }
        if (time >= end)
            *this = {};
        return total;
    }

    void Reload::Interrupt() noexcept
    {
        if (period > 0.)
            interrupted = true;
    }
}
