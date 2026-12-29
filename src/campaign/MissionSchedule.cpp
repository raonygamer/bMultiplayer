#include <multiplayer/campaign/MissionSchedule.hpp>

#include <multiplayer/campaign/Stage.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::campaign
{
    MissionSchedule::MissionSchedule(ServerPolicy configuration) :
        policy(std::move(configuration)),
        level(policy.Level),
        difficulty(policy.Difficulty),
        queued(policy.Start == StartMode::Automatic)
    {
    }

    bool MissionSchedule::Select(std::optional<unsigned> resource, std::optional<unsigned> mode) noexcept
    {
        if ((resource && !ValidStage(*resource, 1)) || (mode && *mode > 3))
            return false;
        if (resource)
        {
            level = static_cast<std::uint8_t>(*resource);
            if (policy.Victory == VictoryMode::Playlist && !policy.Playlist.empty() && policy.Playlist[cursor] != level)
            {
                const auto it = std::ranges::find(policy.Playlist, level);
                cursor = it == policy.Playlist.end() ? policy.Playlist.size() - 1 : static_cast<std::size_t>(it - policy.Playlist.begin());
            }
        }
        if (mode)
            difficulty = static_cast<std::uint8_t>(*mode);
        queued = true;
        return true;
    }

    void MissionSchedule::Started() noexcept
    {
        queued = false;
        emptySince.reset();
    }

    void MissionSchedule::Reset() noexcept
    {
        queued = policy.Start == StartMode::Automatic;
        emptySince.reset();
    }

    void MissionSchedule::Won(std::span<const std::uint8_t> order) noexcept
    {
        Started();
        switch (policy.Victory)
        {
        case VictoryMode::Campaign: {
            const auto it = std::ranges::find(order, level);
            if (it == order.end() || it + 1 == order.end() || !ValidStage(*(it + 1), 1))
                return;
            level = *(it + 1);
            break;
        }
        case VictoryMode::Playlist:
            if (policy.Playlist.empty())
                return;
            cursor = (cursor + 1) % policy.Playlist.size();
            level = policy.Playlist[cursor];
            break;
        case VictoryMode::Manual:
            return;
        case VictoryMode::Repeat:
            break;
        }
        Reset();
    }

    Occupancy MissionSchedule::Observe(bool occupied, std::uint64_t now) noexcept
    {
        if (occupied || policy.Empty == EmptyMode::Run)
        {
            emptySince.reset();
            return Occupancy::Run;
        }
        if (policy.Empty == EmptyMode::Reset)
            return Occupancy::Reset;
        if (!emptySince)
            emptySince = now;
        if (policy.Empty == EmptyMode::Grace && now >= *emptySince && now - *emptySince >= 1000ull * policy.GraceSeconds)
            return Occupancy::Reset;
        return Occupancy::Pause;
    }
}
