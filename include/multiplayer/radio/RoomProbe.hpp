#pragma once

#include <multiplayer/campaign/Sightline.hpp>
#include <multiplayer/radio/Acoustics.hpp>

namespace multiplayer::radio
{
    /// Estimates the enclosure at the listener in units with no active I3DL2 room.
    class MULTIPLAYER_API RoomProbe
    {
    public:
        /// Five horizontal and four overhead directions, in metres to the first solid surface.
        struct Distances
        {
            std::array<float, 5> Walls{}; ///< Horizontal probes around the listener.
            std::array<float, 4> Roof{};  ///< Upward probes at different azimuths.
        };

        /// @param lengths Collision distances capped at the probe radius.
        /// @return Broad acoustic class. A single tree or isolated wall cannot enclose the listener.
        static Space Classify(const Distances& lengths) noexcept;

        /// @param world Stable mission world, valid only during this title tick.
        /// @param listener Current listener pose and unit identity.
        /// @param now Monotonic milliseconds.
        /// @return Last complete sample at this location.
        Space Measure(black::World& world, const Player& listener, std::uint64_t now);

        /// @return Most recent classification without scheduling another collision query.
        Space GetSpace() const noexcept
        {
            return space;
        }

        /// Discard the last sector on disconnect or when the title supplies a native room.
        void Reset() noexcept;

    private:
        campaign::Sightline ray;       ///< Reused aligned trace arguments.
        Vector position{};             ///< Origin of this sweep.
        Distances distances;           ///< Most recent sweep.
        unsigned next = 0;             ///< Direction in the sweep.
        std::uint64_t sampled = 0;     ///< Last completed sweep.
        unsigned sector = 0;           ///< Mission and streaming unit.
        Space space = Space::Open;     ///< Last stable result.
        Space candidate = Space::Open; ///< Pending classification while crossing cover.
    };
}
