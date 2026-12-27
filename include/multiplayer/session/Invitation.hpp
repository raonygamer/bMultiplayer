#pragma once

#include <multiplayer/platform/Endpoint.hpp>

#include <foundry/network/Identity.hpp>
#include <nlohmann/json_fwd.hpp>

#include <optional>
#include <string>

namespace multiplayer::session
{
    /// Transport and admission choice made when opening a room.
    enum class Access : std::uint8_t
    {
        LAN,    ///< Trusted addresses and automatic discovery.
        Invite, ///< Protected room requiring a fresh secret from the host.
        Public, ///< Protected server open to players with the pinned server link.
    };

    /// Host-controlled access. Address and port here only affect the shared link.
    struct MULTIPLAYER_API Hosting
    {
        Access Mode = Access::LAN;  ///< Never opt into Internet access implicitly.
        bool Dedicated = false;     ///< Omit the local player.
        std::string Advertise = {}; ///< Reachable address or empty for the bound interface or LAN route.
        std::uint16_t Port = 0;     ///< Forwarded port or zero for the bound port.

        /// @param options Trusted server settings read from the local session file.
        /// @return Access explicitly selected for this host.
        /// @throws std::invalid_argument If an option could publish an unintended address or room type.
        static Hosting Parse(const nlohmann::json& options);
    };

    /// A single clipboard value. The explicit format distinguishes an incomplete
    /// private invitation from a public link. Never include its text in a log.
    struct MULTIPLAYER_API Invitation
    {
        static constexpr std::size_t Limit = 160;           ///< Maximum accepted clipboard bytes, including surrounding whitespace.
        platform::Endpoint Server;                          ///< Numeric IPv4 and shared TCP/UDP port.
        foundry::network::Fingerprint Key;                  ///< Pinned server identity.
        std::optional<foundry::network::AccessToken> Token; ///< Secret present only for a private game.

        /// @return Valid server link, empty if there is no complete destination.
        std::string Text() const;
        /// @param text Complete public link or private invitation.
        /// @return Validated address and credentials, or empty on malformed input.
        static std::optional<Invitation> Parse(std::string_view text);
    };
}
