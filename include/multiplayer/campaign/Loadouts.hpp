#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/Partner.hpp>
#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::campaign
{
    /// Key of the script object that created a character.
    using Identity = std::array<std::uint32_t, 2>;

    /// A host character's equipment for one lifetime of its spawn.
    struct Loadout
    {
        Identity Key = {};           ///< Script identity, independent of local brain slots.
        std::uint8_t Generation = 0; ///< Same occupant as the pose and death records.
        std::uint8_t Weapon = 0;     ///< Zero-based index into BLACK's shared weapon table.
        std::uint8_t Suppressed = 0; ///< Suppressor fitted.
        std::uint8_t Reloading = 0;  ///< The host started a reload.
    };

    /// Optional host value sent on changes and on the ordinary room refresh.
    /// The full 16-character pose already occupies a path MTU. Leave it intact
    /// and match the less frequent equipment changes by lifetime, not array index.
    struct MULTIPLAYER_API Loadouts
    {
        std::uint8_t Revision = 1;                               ///< Equipment record format.
        std::uint8_t Level = 0;                                  ///< Mission on disc.
        std::uint8_t Unit = 0;                                   ///< Streaming unit of the snapshot.
        std::uint8_t Load = 0;                                   ///< Host attempt.
        std::array<Loadout, protocol::NPCCount> Characters = {}; ///< Alive armed characters, followed by empty keys.

        /// @param count Occupied records starting at the front.
        /// @return Host value or an empty span for an invalid count.
        Bytes Encode(std::size_t count) const noexcept;

        /// @param data Latest optional loadouts from the host.
        /// @param host Current host player state.
        /// @return Equipment for the same mission and attempt or an empty snapshot.
        static Loadouts Decode(Bytes data, const Player& host) noexcept;

        /// @param key Spawn shared across machines.
        /// @param generation Expected occupant.
        /// @return Matching equipment, or null if the spawn or lifetime is absent.
        const Loadout* Find(Identity key, std::uint8_t generation) const noexcept;
    };

    static_assert(sizeof(Loadout) == 12 && offsetof(Loadouts, Characters) == 4 && sizeof(Loadouts) <= protocol::MaxValue);
}
