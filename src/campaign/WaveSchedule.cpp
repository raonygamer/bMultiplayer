#include <multiplayer/campaign/WaveSchedule.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    void WaveSchedule::Reset() noexcept
    {
        if (count)
            *this = {};
        else
            rate = {};
    }

    bool WaveSchedule::Required(Identity soldier) const noexcept
    {
        if (!count || soldier == Identity{})
            return false;
        const auto found = std::ranges::find(entries, soldier, &Entry::Soldier);
        return found != entries.end() && !found->Cleared && waves[found->Batch].Required;
    }

    WaveSchedule::Entry* WaveSchedule::Find(Identity source) noexcept
    {
        if (!count || source == Identity{})
            return nullptr;
        const auto found = std::ranges::find(entries, source, &Entry::Source);
        return found == entries.end() ? nullptr : &*found;
    }

    bool WaveSchedule::Begin(std::span<const Arrival> attack, float now, std::uint8_t scale) noexcept
    {
        if (scale == ServerRules::Unit || attack.size() < 2 || attack.size() > Limit - count)
            return false;
        bool required = false;
        for (std::size_t i = 0; i < attack.size(); ++i)
        {
            const auto& point = attack[i];
            const auto prior = attack.first(i);
            if (point.Source == Identity{} || Find(point.Source) || !std::isfinite(point.Delay) || point.Delay < 0 ||
                std::ranges::find(prior, point.Source, &Arrival::Source) != prior.end())
                return false;
            required |= point.Required;
        }

        // Every live wave owns at least one entry. The capacity check above
        // guarantees a free wave and space for every member before taking credit.
        auto wave = std::ranges::find(waves, 0u, &Wave::Members);
        *wave = { now, rate.Take(scale, required), static_cast<unsigned>(attack.size()), required };
        const auto batch = static_cast<std::size_t>(wave - waves.begin());
        auto entry = entries.begin();
        for (const auto& point : attack)
        {
            while (entry->Source != Identity{})
                ++entry;
            *entry++ = { point.Source, {}, point.Delay, batch, false };
        }
        count += attack.size();
        return true;
    }

    bool WaveSchedule::Hold(const Entry& entry, float now) const noexcept
    {
        const auto& wave = waves[entry.Batch];
        return wave.Passes > 1 || now < wave.Start;
    }

    bool WaveSchedule::Skip(const Entry& entry) const noexcept
    {
        return !waves[entry.Batch].Passes;
    }

    bool WaveSchedule::Due(const Entry& entry, float now) const noexcept
    {
        const auto& wave = waves[entry.Batch];
        return wave.Passes > 1 && !entry.Cleared && entry.Soldier == Identity{} && now >= wave.Start + entry.Delay;
    }

    bool WaveSchedule::CanReuse(const Entry& waiting, const Entry& other, float now) const noexcept
    {
        if (!other.Cleared || other.Soldier == Identity{} || waiting.Batch != other.Batch || waiting.Source == Identity{})
            return false;
        const auto& wave = waves[waiting.Batch];
        return wave.Required && Due(waiting, now) && now >= wave.Start + waiting.Delay + Intermission;
    }

    void WaveSchedule::Retry(Entry& entry, float now) const noexcept
    {
        const auto& wave = waves[entry.Batch];
        const float budget = wave.Required ? 20.f : 5.f;
        // Soldiers already fighting can occupy every mission controller.
        // Count a stall only once their own attack stops making progress.
        const auto due = wave.Start + entry.Delay;
        const auto since = wave.Required ? std::max(due, wave.LastActive) : due;
        if (now >= since + budget)
            entry.Cleared = true;
    }

    void WaveSchedule::Release(Entry& entry) noexcept
    {
        if (entry.Source == Identity{})
            return;
        --waves[entry.Batch].Members;
        --count;
        entry = {};
    }

    void WaveSchedule::Advance(float now) noexcept
    {
        std::array<unsigned, Limit> cleared{};
        for (const auto& entry : entries)
            if (entry.Cleared)
                ++cleared[entry.Batch];
            else if (entry.Soldier != Identity{})
                waves[entry.Batch].LastActive = now;
        for (std::size_t i = 0; i < waves.size(); ++i)
        {
            auto& wave = waves[i];
            if (!wave.Members || wave.Passes <= 1 || cleared[i] != wave.Members)
                continue;
            wave.Start = now + Intermission;
            wave.LastActive = -1.f;
            --wave.Passes;
            for (auto& entry : entries)
                if (entry.Source != Identity{} && entry.Batch == i)
                {
                    entry.Soldier = {};
                    entry.Cleared = false;
                }
        }
    }
}
