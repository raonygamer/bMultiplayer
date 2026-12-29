#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/Rules.hpp>

namespace multiplayer::campaign
{
    /// Host preferences persist across rooms. A guest never saves another host's settings.
    class MULTIPLAYER_API RoomSettings
    {
    public:
        /// @param network Transport after receiving this frame's control values.
        void Update(API& network) noexcept;

        /// @param network Room whose host made the edit.
        /// @param settings Replacement rules for the current room.
        /// @return Whether an authoritative host update was accepted.
        bool Set(API& network, const ServerRules& settings) noexcept;

        /// @return Current host selection. Empty before a guest receives its first valid value.
        const std::optional<ServerRules>& Get() const noexcept
        {
            return active;
        }

        /// @return Percent of the difficulty's health pool to restore on the next revival.
        std::uint8_t RespawnPercent() const noexcept
        {
            return active ? active->RespawnHealth : ServerRules::FullHealth;
        }

        /// @return The override for the current party, if any.
        std::optional<bool> Unlimited() const noexcept
        {
            return active ? active->Unlimited() : std::nullopt;
        }

    private:
        ServerRules preferences;           ///< Defaults for this operator's next server.
        std::optional<ServerRules> active; ///< Last valid host value, including through a packet gap.
        std::uint32_t host = 0;            ///< Session identity of the current authority.
    };
}
