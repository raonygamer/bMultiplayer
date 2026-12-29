#pragma once

#include <multiplayer/Export.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>

/// Validated online lobby metadata, independent of provider headers.
namespace multiplayer::protocol::compat
{
    using Peer = std::uint64_t; ///< Opaque, nonzero handle assigned by the authenticated online provider.

    /// One string attribute from a lobby snapshot.
    struct Attribute
    {
        std::string_view Key;   ///< Case-sensitive service key.
        std::string_view Value; ///< Borrowed until the snapshot has been consumed.
    };

    /// Service metadata. Identity, privacy, capacity and owner come from the provider.
    /// Never derive them from the publishable attributes.
    struct Lobby
    {
        std::string_view Bucket;               ///< Search partition.
        std::string_view ID;                   ///< Full service lobby ID.
        Peer Owner;                            ///< Provider-confirmed lobby owner.
        std::uint32_t Capacity;                ///< Maximum lobby members including the host.
        std::uint32_t Free;                    ///< Available provider slots before shared local players.
        bool Public;                           ///< Advertised in public searches.
        std::span<const Attribute> Attributes; ///< Public attributes and any member-only seat assignments.
    };

    /// Rules communicated in the directory, title heartbeat and mission briefing.
    struct Settings
    {
        std::uint8_t Capacity = 0; ///< Two to four total players.
        std::uint8_t Skill = 0;    ///< Campaign difficulty, zero to three.
        std::uint8_t Lives = 0;    ///< Respawn limit, zero to 99.
        bool FriendlyFire = false; ///< Team damage.
        bool Silver = false;       ///< Silver weapons.

        /// @param other Rules to compare.
        /// @return Whether all advertised rules match.
        bool operator==(const Settings& other) const noexcept = default;
    };

    /// A validated, self-contained directory entry for the v3.0.2 guest protocol.
    struct Listing
    {
        static constexpr std::string_view Bucket = "BLCKONLINE1";                         ///< Online search partition.
        static constexpr std::string_view Build = "7BE592AB";                             ///< Exact public release protocol fingerprint.
        static constexpr std::string_view Socket = "BLCK7BE592AB";                        ///< P2P socket for this release only.
        static constexpr std::array<std::uint8_t, 8> Levels = { 0, 1, 5, 3, 4, 6, 7, 8 }; ///< Directory order to BLACK disc level.

        std::array<char, 11> ID{};    ///< Full lobby ID, without a terminator.
        std::array<char, 13> Title{}; ///< Twelve display characters plus terminator.
        Peer Owner = 0;               ///< Owner at the time of the query.
        std::uint32_t Room = 0;       ///< Independent nine-digit packet room.
        Settings Rules;               ///< Current advertised settings.
        std::uint16_t Ping = 0;       ///< Host-advertised latency, milliseconds.
        std::uint8_t Players = 0;     ///< Provider members plus local participants.
        std::uint8_t Mission = 0;     ///< Zero-based index in Levels.

        /// @param code Six characters supplied by the player.
        /// @return Service lobby ID for an exact invite lookup or no ID for an invalid code.
        MULTIPLAYER_API static std::optional<std::array<char, 11>> Lookup(std::string_view code) noexcept;

        /// @param lobby Metadata for an advertised room or a single invite result.
        /// @param code Empty for public browsing. Private rooms require the exact six-character invite.
        /// @return A free, matching game or no entry if it cannot be joined.
        MULTIPLAYER_API static std::optional<Listing> Find(const Lobby& lobby, std::string_view code = {}) noexcept;

        /// @param lobby Fresh provider snapshot after joining, possibly full.
        /// @return Whether this is still the selected room with the same owner, build and capacity.
        MULTIPLAYER_API bool Matches(const Lobby& lobby) const noexcept;

        /// @return Six-character invite code for this room.
        std::string_view Code() const noexcept
        {
            return { ID.data() + 5, 6 };
        }
    };
}
