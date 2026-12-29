#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/Rules.hpp>

#include <filesystem>
#include <memory>

namespace foundry
{
    class Settings;
}

namespace multiplayer::campaign
{
    /// Host preferences persist across rooms. A guest never saves another host's settings.
    class MULTIPLAYER_API RoomSettings
    {
    public:
        /// @param path Rules owned by this operator, or an empty path for an in-memory room.
        explicit RoomSettings(const std::filesystem::path& path = {});
        /// Flush any edits made just before the room closed.
        ~RoomSettings();

        /// @return Last local choices before any explicit session overrides.
        const ServerRules& GetDefaults() const noexcept
        {
            return preferences;
        }

        /// @param network Transport after receiving this frame's control values.
        void Update(API& network) noexcept;

        /// @param network Server being configured.
        /// @param settings Launch overrides for this room only.
        /// @return Whether the server published its rules.
        bool Publish(API& network, const ServerRules& settings) noexcept;

        /// @param network Room whose host made the edit.
        /// @param settings Replacement rules to remember for the local host.
        /// @return Whether an authoritative host update was accepted.
        bool Set(API& network, const ServerRules& settings) noexcept;

        /// Save accepted host edits together when leaving the rules menu.
        void Save();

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
        std::unique_ptr<foundry::Settings> file; ///< Separate from voice preferences and launch options.
        bool edited = false;                     ///< Only a local host's accepted menu changes reach disk.
        ServerRules preferences;                 ///< Defaults for this operator's next server.
        std::optional<ServerRules> active;       ///< Last valid host value, including through a packet gap.
        std::uint32_t host = 0;                  ///< Session identity of the current authority.
    };
}
