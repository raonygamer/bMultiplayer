#include <multiplayer/campaign/ServerPolicy.hpp>

#include <multiplayer/campaign/Stage.hpp>

#include <nlohmann/json.hpp>

#include <array>
#include <stdexcept>
#include <string_view>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param value JSON scalar.
        /// @param field Configuration key for diagnostics.
        /// @param maximum Largest permitted value before narrowing.
        /// @return Checked unsigned integer.
        unsigned Number(const nlohmann::json& value, const char* field, unsigned maximum)
        {
            if (!value.is_number_integer() || value < 0 || value.get<std::uint64_t>() > maximum)
                throw std::invalid_argument(field);
            return value.get<unsigned>();
        }

        /// @param value JSON scalar in the startup settings or playlist.
        /// @return Valid disc level, including the gap at resource two.
        std::uint8_t Resource(const nlohmann::json& value)
        {
            const auto level = Number(value, "level", 255);
            if (!ValidStage(level, 1))
                throw std::invalid_argument("level");
            return static_cast<std::uint8_t>(level);
        }

        /// @tparam T Policy enumeration.
        /// @tparam N Number of supported names in enum order.
        /// @param settings Dedicated configuration.
        /// @param key Policy name.
        /// @param names Accepted spellings.
        /// @return The selected mode or the first entry when omitted.
        template <typename T, std::size_t N>
        T Mode(const nlohmann::json& settings, const char* key, const std::array<const char*, N>& names)
        {
            const auto it = settings.find(key);
            if (it == settings.end())
                return T{};
            for (std::size_t i = 0; i < N; ++i)
                if (*it == names[i])
                    return static_cast<T>(i);
            throw std::invalid_argument(key);
        }
    }

    ServerPolicy ServerPolicy::Parse(const nlohmann::json& settings)
    {
        if (!settings.is_object())
            throw std::invalid_argument("session");
        ServerPolicy result;
        if (settings.contains("level"))
            result.Level = Resource(settings.at("level"));
        if (settings.contains("difficulty"))
            result.Difficulty = static_cast<std::uint8_t>(Number(settings.at("difficulty"), "difficulty", 3));
        result.Start = Mode<StartMode>(settings, "start_mode", std::array{ "manual", "automatic" });
        result.Wipe = Mode<WipeMode>(settings, "on_wipe", std::array{ "checkpoint", "restart", "manual" });
        result.Victory = Mode<VictoryMode>(settings, "on_victory", std::array{ "campaign", "repeat", "manual", "playlist" });
        result.Empty = Mode<EmptyMode>(settings, "when_empty", std::array{ "pause", "grace", "reset", "run" });
        if (settings.contains("grace_seconds"))
            result.GraceSeconds = Number(settings.at("grace_seconds"), "grace_seconds", 86400);
        if (result.Empty == EmptyMode::Grace && !result.GraceSeconds)
            throw std::invalid_argument("grace_seconds");
        if (settings.contains("playlist"))
        {
            const auto& list = settings.at("playlist");
            if (!list.is_array() || list.empty() || list.size() > 256)
                throw std::invalid_argument("playlist");
            result.Playlist.reserve(list.size());
            for (const auto& item : list)
                result.Playlist.push_back(Resource(item));
        }
        if (result.Victory == VictoryMode::Playlist)
        {
            if (result.Playlist.empty())
                throw std::invalid_argument("playlist");
            result.Level = result.Playlist.front();
        }
        return result;
    }
}
