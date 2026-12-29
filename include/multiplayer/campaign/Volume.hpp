#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

namespace multiplayer::campaign
{
    /// Geometry shared by script sweeps and a pending streaming boundary.
    class MULTIPLAYER_API Volume
    {
    public:
        /// @param inverse World-to-area transform, translation in the final row.
        /// @param half Positive half sizes in the area's own axes.
        Volume(const std::array<std::array<float, 4>, 4>& inverse, const Vector& half) noexcept;

        /// @param start Previous feet.
        /// @param end Current feet.
        /// @param minimum Lower extents in the local frame.
        /// @param height Current height of the actor.
        /// @param pointOnly This area tests the final position even during a step.
        /// @return True when this actor's centre intersects the local box.
        /// @note USA 0x1C92E6 transforms each endpoint before lifting its local Y by half the height.
        bool Crosses(const Vector& start, const Vector& end, const Vector& minimum, float height, bool pointOnly) const noexcept;

        /// @param start Previous feet.
        /// @param end Current feet.
        /// @return Sign of motion across the thin axis, zero for an ambiguous direction.
        int Direction(const Vector& start, const Vector& end) const noexcept;

        /// @param feet Current position.
        /// @param direction Original crossing direction.
        /// @return True after backing out through the same doorway.
        bool Returned(const Vector& feet, int direction) const noexcept;

        /// @param start Last accepted sample.
        /// @param end Latest feet.
        /// @return False for jumps, which are tested only at the destination.
        static bool Continuous(const Vector& start, const Vector& end) noexcept;

        /// @param leader Current server-controlled player waiting at an observed boundary.
        /// @param member Newly placed teammate in the same resident unit.
        /// @return True within one of the native rally rings at that boundary.
        static bool Together(const Player& leader, const Player& member) noexcept;

        /// @param path Positions received since the last sweep.
        /// @param next Sequence of the first position the walker has yet to consume.
        /// @return True if the last swept position is still connected to the current one.
        static bool Continues(const Path& path, std::uint64_t next) noexcept;

    private:
        /// @param point World position.
        /// @param axis Box axis.
        /// @return Coordinate relative to the centre of the box.
        float Local(const Vector& point, unsigned axis) const noexcept;

        const std::array<std::array<float, 4>, 4>& transform; ///< Borrowed script transform.
        const Vector& size;                                   ///< Borrowed half lengths in metres.
        unsigned thin = 0;                                    ///< Axis perpendicular to the door.
    };
}
