#pragma once

#include <foundry/network/Packet.hpp>
#include <multiplayer/API.hpp>

#include <string>
#include <vector>

namespace multiplayer::protocol
{
    inline constexpr std::uint16_t CampaignVersion = 49; ///< Gameplay wire version, independent of admission.

    /// Identity of a running package, independent of the OS and install location.
    struct Package
    {
        std::string UUID;      ///< Manifest UUID.
        std::string ID;        ///< Package ID.
        std::string Namespace; ///< Network namespace.
        std::string Version;   ///< Exact release including any prerelease suffix.
        std::uint32_t API = 0; ///< ABI declared by this package.
        /// @param other Package on the other endpoint.
        /// @return True when the manifest identities match exactly.
        bool operator==(const Package& other) const = default;
    };

    /// Stable first exchange over TCP. Neither endpoint accepts gameplay before checking this list.
    struct MULTIPLAYER_API Compatibility final : foundry::network::PacketOf<Compatibility>
    {
        static constexpr std::string_view Name = "multiplayer:compatibility"; ///< Independent of the campaign protocol.
        std::uint16_t Protocol = CampaignVersion;                             ///< Requested gameplay protocol.
        std::string Image;                                                    ///< Retail executable identity.
        std::string Runner;                                                   ///< Bootstrap version.
        std::string JIT;                                                      ///< Translator version.
        std::string Kernel;                                                   ///< Kernel version.
        Package Runtime;                                                      ///< Selected runtime.
        std::vector<Package> Mods;                                            ///< Started packages, including this mod, sorted by UUID.

        /// @param other Remote installation.
        /// @param detail First differing component for the lobby.
        /// @return Reason to reject the peer, or None.
        JoinError Compare(const Compatibility& other, std::string& detail) const;
        /// @param reader Bounded input after the packet header.
        /// @return False for a malformed or incomplete payload.
        bool ReadPayload(Reader& reader) override;
        /// @param writer Output bounded by the chosen transport.
        /// @return Whether the entire payload fit.
        bool WritePayload(Writer& writer) const override;
    };

    /// Opaque label sent only over the room's private control stream. Grants no privileges.
    using ResumeKey = std::array<std::uint32_t, 4>;

    /// Sent after both ends have compared exact builds and loaded packages.
    struct MULTIPLAYER_API Enter final : foundry::network::PacketOf<Enter, CampaignVersion>
    {
        static constexpr std::string_view Name = "multiplayer:enter"; ///< Private admission request.
        ResumeKey Resume = {};                                        ///< Empty for the first connection.

        /// @param reader Admission stream.
        /// @return Whether all fields were present.
        bool ReadPayload(Reader& reader) override;
        /// @param writer Bounded admission stream.
        /// @return Whether all fields fit.
        bool WritePayload(Writer& writer) const override;
    };

    /// Server decision, valid only on the current dual-protocol connection.
    struct MULTIPLAYER_API Assignment final : foundry::network::PacketOf<Assignment>
    {
        static constexpr std::string_view Name = "multiplayer:assignment"; ///< Private reply to the joining client.
        std::uint32_t Server = 0;                                          ///< Server incarnation.
        ResumeKey Resume = {};                                             ///< Host-issued continuity label for automatic reconnects.
        std::uint32_t Participant = 0;                                     ///< Server-assigned occupant identity.
        std::uint8_t Slot = Unassigned;                                    ///< Unassigned when the server is full.
        bool Dedicated = false;                                            ///< Server has no local player.
        /// @param reader Bounded input after the packet header.
        /// @return False for a malformed or incomplete payload.
        bool ReadPayload(Reader& reader) override;
        /// @param writer Output bounded by the chosen transport.
        /// @return Whether the entire payload fit.
        bool WritePayload(Writer& writer) const override;
    };

    /// A terminal decision from the host. No text, addresses or credentials cross this path.
    struct MULTIPLAYER_API Removal final : foundry::network::PacketOf<Removal, CampaignVersion>
    {
        static constexpr std::string_view Name = "multiplayer:removal"; ///< Private host-to-guest decision.
        JoinError Reason = JoinError::None;                             ///< Only duplicate, kicked and banned are legal.

        /// @param reader Private TCP message.
        /// @return Whether the host reported a recognized denial.
        bool ReadPayload(Reader& reader) override;
        /// @param writer Private TCP message.
        /// @return Whether the decision was valid and fit.
        bool WritePayload(Writer& writer) const override;
        /// @return Whether this message carries a legal removal reason.
        bool Valid() const noexcept;
    };

    /// Public summary, carrying no player or mod inventory.
    struct MULTIPLAYER_API Listing final : foundry::network::PacketOf<Listing>
    {
        static constexpr std::string_view Name = "multiplayer:listing"; ///< Discovery reply type.
        std::uint32_t Server = 0;                                       ///< Deduplicates loopback and LAN replies.
        std::string Image;                                              ///< Retail identity.
        std::string Title;                                              ///< Public room name.
        bool Full = false;                                              ///< Admission capacity.
        /// @param reader Bounded input after the packet header.
        /// @return False for a malformed or incomplete payload.
        bool ReadPayload(Reader& reader) override;
        /// @param writer Output bounded by the chosen transport.
        /// @return Whether the entire payload fit.
        bool WritePayload(Writer& writer) const override;
    };
}
