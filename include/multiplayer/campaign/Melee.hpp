#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Sightline.hpp>

#include <optional>

namespace multiplayer::campaign
{
    /// Server-side sweep of the weapon butt against live character capsules.
    class MULTIPLAYER_API Melee
    {
    public:
        /// @param origin Attacker's eye.
        /// @param forward Server look at the swing marker.
        /// @param feet Bottom of the target character.
        /// @param diameter Native character diameter.
        /// @param height Current standing or crouched height.
        /// @return Point to test for cover when the target overlaps the attack.
        static std::optional<Vector> Contact(const Vector& origin, const Vector& forward, const Vector& feet, float diameter, float height) noexcept;

        /// @param world Current server mission.
        /// @param sight Server cover queries.
        /// @param actors Active independent squad bodies.
        /// @param party Admitted players.
        /// @param slot Attacker's seat.
        /// @param origin Server eye.
        /// @param forward Direction of the attack.
        /// @return Closest exposed body, or null if the first contact is protected.
        static black::Character* Select(black::World& world, Sightline& sight, const Actors& actors, const API& party, std::uint8_t slot, const Vector& origin, const Vector& forward);
    };
}
