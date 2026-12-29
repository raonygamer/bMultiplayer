#pragma once

#include <foundry/black/Collision.hpp>
#include <multiplayer/API.hpp>

namespace multiplayer::campaign
{
    /// Short gameplay queries against the server's static and moving cover.
    class Sightline
    {
    public:
        Sightline() = default;
        Sightline(const Sightline&) = delete;
        Sightline& operator=(const Sightline&) = delete;
        /// Release the title argument block.
        ~Sightline();

        /// @param world Server mission containing the two points.
        /// @param from Origin established by the simulation.
        /// @param to Point the interaction would reach.
        /// @param obstacle Optional first obstruction for inspecting an occluded contact.
        /// @return True only after a successful, unobstructed sector and prop query.
        bool Clear(black::World& world, const Vector& from, const Vector& to, black::WorldHit* obstacle = nullptr);

    private:
        /// Native aligned arguments for the ground and prop collision mask.
        struct Arguments
        {
            black::WorldHit Hit; ///< Nearest surface.
            black::Vector4 From; ///< Segment start.
            black::Vector4 To;   ///< Segment end.
        };

        foundry::GPointer<void> allocation;     ///< Base address retained for release.
        foundry::GPointer<Arguments> arguments; ///< Aligned block reused for the next query.
    };
}
