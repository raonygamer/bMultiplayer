#pragma once

#include <multiplayer/API.hpp>

#include <array>
#include <format>
#include <string>

namespace multiplayer::ui
{
    /// @param raw Local operator name or bounded remote nickname.
    /// @return Text for BLACK's menu alphabet. Brackets are reserved for the slot suffix.
    inline std::string Caption(std::string_view raw)
    {
        std::string name;
        for (auto c : raw.substr(0, 18))
            if (c >= ' ' && c <= '~' && c != '[' && c != ']')
                name += c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
        const auto first = name.find_first_not_of(' ');
        return first == name.npos ? "PLAYER" : name.substr(first, name.find_last_not_of(' ') + 1 - first);
    }

    /// Cache the room's names until a participant leaves or is replaced.
    class Callsigns
    {
    public:
        /// @param service Source of slot owners and their immutable callsigns.
        void Update(const API& service)
        {
            bool changed = false;
            for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            {
                const auto* player = service.GetPlayer(slot);
                const auto id = player ? service.GetParticipant(slot) : 0;
                if (id == participants[slot])
                    continue;
                participants[slot] = id;
                names[slot] = player ? Caption(player->Name.data()) : std::string{};
                changed = true;
            }
            if (!changed)
                return;
            for (std::size_t i = 0; i < Capacity; ++i)
            {
                labels[i] = names[i];
                if (!participants[i])
                    continue;
                for (std::size_t j = 0; j < Capacity; ++j)
                    if (i != j && names[i] == names[j])
                    {
                        labels[i] = std::format("{:.14} [{}]", names[i], i + 1);
                        break;
                    }
                paused[i] = labels[i] + "  PAUSED";
            }
        }

        /// @param slot Participant index in the room.
        /// @param stopped Show the pause label on a teammate marker.
        /// @return Caption for the current occupant, or an empty string.
        const std::string& Get(std::uint8_t slot, bool stopped = false) const noexcept
        {
            return stopped && participants[slot] ? paused[slot] : labels[slot];
        }

    private:
        std::array<std::uint32_t, Capacity> participants = {}; ///< Session identities behind the last set of labels.
        std::array<std::string, Capacity> names = {};          ///< Sanitized names before disambiguation.
        std::array<std::string, Capacity> paused = {};         ///< Alternate labels while a partner is in the pause menu.
        std::array<std::string, Capacity> labels = {};         ///< Names with a seat number only when duplicated.
    };
}
