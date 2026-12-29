#include <multiplayer/campaign/WaveSchedule.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    void WaveSchedule::Reset() noexcept
    {
        // The first activation always uses slot zero. Keep its timestamp
        // until reset, even if every spawn was skipped on that same tick.
        if (waves.front().Activation >= 0.f)
            *this = {};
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

    WaveSchedule::Entry* WaveSchedule::Begin(Identity source, std::uint32_t unit, float now, float delay, std::uint8_t scale, bool required) noexcept
    {
        if (auto* existing = Find(source))
            return existing;
        if (source == Identity{} || count == Limit || scale == ServerRules::Unit)
            return nullptr;
        auto batch = std::ranges::find_if(waves, [&](const Wave& wave)
        {
            return wave.Unit == unit && wave.Activation == now && wave.Required == required;
        });
        if (batch == waves.end())
        {
            // Even a skipped wave may release every point in the tick that
            // armed it. Keep its decision until the next simulation tick.
            batch = std::ranges::find_if(waves, [now](const Wave& wave)
            {
                return !wave.Members && wave.Activation != now;
            });
            if (batch == waves.end())
                return nullptr;
            *batch = { unit, now, now, rate.Take(scale, required), 0, required };
        }
        auto entry = std::ranges::find(entries, Identity{}, &Entry::Source);
        *entry = { source, {}, delay, static_cast<std::size_t>(batch - waves.begin()), false };
        ++batch->Members;
        ++count;
        return &*entry;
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
