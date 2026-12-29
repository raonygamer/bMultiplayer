#include <multiplayer/campaign/WeaponCue.hpp>

#include <foundry/black/FirstPersonFile.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/WaveBank.hpp>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param bank Animation section from the local disc.
        /// @param offset Section-relative string.
        /// @return A short terminated name or the empty view.
        std::string_view Text(std::span<const std::byte> bank, std::size_t offset) noexcept
        {
            if (!offset || offset >= bank.size())
                return {};
            const auto* first = reinterpret_cast<const char*>(bank.data() + offset);
            const auto* end = static_cast<const char*>(std::memchr(first, 0, std::min<std::size_t>(bank.size() - offset, 32)));
            return end ? std::string_view(first, static_cast<std::size_t>(end - first)) : std::string_view{};
        }

        /// @param cue One sound event.
        /// @return Sort key in clip order, then time order.
        constexpr std::uint32_t Order(const WeaponCue& cue) noexcept
        {
            return (static_cast<std::uint32_t>(cue.Time.Clip) << 16) | cue.Time.Tick;
        }
    }

    ActionTime ActionTime::At(std::string_view name, float cursor) noexcept
    {
        if (name.size() < 6 || !name.substr(name.size() - 6).starts_with("_S_") || !(cursor >= 0.f && cursor <= 512.f))
            return {};
        ActionTime result;
        const auto* end = name.data() + name.size();
        const auto parsed = std::from_chars(end - 3, end, result.Clip);
        result.Tick = static_cast<std::uint16_t>(cursor * 4.f + .5f);
        return parsed.ec == std::errc{} && parsed.ptr == end && result.Valid() ? result : ActionTime{};
    }

    bool ActionTime::Valid() const noexcept
    {
        switch (Clip)
        {
        case 0:
            return !Tick;
        case 100: // Firing cycle, including the shotgun pump and revolver hammer.
        case 101: // Magazine change.
        case 102: // Draw.
        case 103: // Stow.
        case 105: // Fire selector.
        case 110: // Empty.
        case 111: // Strike.
        case 112: // Fit or remove a suppressor.
        case 113:
        case 114:
        case 125: // Secondary weapon changes.
        case 126:
        case 180: // Open, insert, close.
        case 181:
        case 182:
        case 501: // Accelerated reload and shell loop.
        case 502:
            return Tick <= 2048;
        default:
            return false;
        }
    }

    void WeaponSounds::Read(std::span<const std::byte> bank, std::uint16_t clip, std::uint32_t markers, std::uint32_t count, float last, float scale)
    {
        if (!clip || !ActionTime{ clip, 0 }.Valid() || !(scale > 0.f && scale <= 8.f) || !markers || markers >= bank.size() || count > 128 ||
            count > (bank.size() - markers) / sizeof(black::AnimationTrigger))
            return;
        for (std::size_t i = 0; i < count; ++i)
        {
            black::AnimationTrigger trigger;
            std::memcpy(&trigger, bank.data() + markers + i * sizeof(trigger), sizeof(trigger));
            const auto channel = Text(bank, trigger.Name);
            const bool shared = channel == "animtrigger:audio";
            if ((!shared && channel != "animtrigger:gunaudio") || !(trigger.Frame >= 0.f && trigger.Frame <= last && trigger.Frame * scale <= 512.f) ||
                !trigger.Arguments || trigger.Arguments >= bank.size() || sizeof(black::AnimationArgument) > bank.size() - trigger.Arguments)
                continue;
            black::AnimationArgument value;
            std::memcpy(&value, bank.data() + trigger.Arguments, sizeof(value));
            if (value.Format != 2)
                continue;
            const auto name = Text(bank, value.Text);
            const auto key = black::ResourceKey::Encode(name);
            if (!key || !*key || name.starts_with("BG1_") || name.starts_with("bg1_"))
                continue;
            Events.push_back({ { clip, static_cast<std::uint16_t>(trigger.Frame * scale * 4.f + .5f) }, *key, shared });
        }
    }

    void WeaponSounds::Bind(std::span<const std::byte> index, std::span<const std::byte> samples)
    {
        std::ranges::stable_sort(Events, {}, Order);
        if (index.empty() || samples.empty() || Events.empty())
            return;
        const auto entries = black::WaveBank::Read(index, samples);
        if (!entries)
            return;
        for (const auto& wave : *entries)
        {
            if (wave.Encoding != black::WaveBank::Codec::ADPCM || wave.Bits != 4 || wave.Channels != 1 || wave.Data.size() % 36 ||
                wave.Data.empty() || wave.Data.size() > 65536 || !std::ranges::any_of(Events, [&](const auto& cue)
            {
                return !cue.Shared && wave.Key == cue.Key;
            }))
                continue;
            Waves.push_back({ wave.Key, wave.Rate, { wave.Data.begin(), wave.Data.end() } });
        }
    }

    void CueTrack::Discharge(std::uint64_t now) noexcept
    {
        // A full-auto clip can have two pin sounds per round. Cover only
        // shots confirmed by the simulation, within the arm track's lifetime.
        parts = std::min(Burst, (now - firing <= 200 ? parts : 0u) + 2);
        firing = now;
    }

    std::span<const WeaponCue> CueTrack::Advance(std::span<const WeaponCue> events, ActionTime action, std::uint64_t now) noexcept
    {
        if (!action.Valid() || (previous.Clip == action.Clip && previous.Tick == action.Tick))
            return {};
        // Repeating the same insertion clip is a new shell. Do not repeat a
        // marker on a held frame, or catch up on sounds from before a join.
        const bool continuous = action.Clip == previous.Clip && action.Tick >= previous.Tick && now - updated <= 200;
        const int lower = std::max(continuous ? static_cast<int>(previous.Tick) : -1, static_cast<int>(action.Tick) - 48);
        previous = action;
        updated = now;
        if (!action.Clip || action.Tick == lower)
            return {};
        const auto clip = static_cast<std::uint32_t>(action.Clip) << 16;
        const auto first = std::ranges::lower_bound(events, clip + static_cast<unsigned>(lower + 1), {}, Order);
        const auto end = std::upper_bound(first, events.end(), clip + action.Tick, [](auto stamp, const auto& cue)
        {
            return stamp < Order(cue);
        });
        // Never spend a shot on reloads, draws or a different action.
        const bool cycling = (action.Clip == 100 || action.Clip == 114) && now - firing <= 200;
        next = std::max(next, now);
        auto allowed = first;
        while (allowed != end && allowed - first < Burst)
        {
            if (cycling && parts)
                --parts;
            else if (next - now < Burst * Interval)
                next += Interval;
            else
                break;
            ++allowed;
        }
        return { first, allowed };
    }
}
