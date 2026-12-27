#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Travel.hpp>

#include <foundry/black/Collision.hpp>
#include <foundry/black/Game.hpp>

#include <optional>

namespace multiplayer::campaign
{
    /// Safe placement after late joins, checkpoints and revives.
    class MULTIPLAYER_API Rally
    {
    public:
        /// @param party Current session.
        /// @param movement Streaming state when the player changes side.
        Rally(API& party, Travel& movement);

        /// Release the collision argument block.
        ~Rally();
        /// @param local Current host sample for the active unit.
        void Observe(const Player& local);

        /// @param world Ready mission.
        /// @param helper Player to rejoin in this unit.
        /// @return True after placing the local character.
        bool Place(black::World& world, const Player& helper);

        /// @param world Active collision scene.
        /// @param helper Partner whose position is the reference.
        /// @param seat Seat being moved, excluded from occupancy tests.
        /// @return Safe feet and heading towards the helper in degrees, empty while the destination is blocked or streaming.
        std::optional<black::Vector4> Landing(black::World& world, const Player& helper, std::uint8_t seat);

        /// @param world Loaded collision scene.
        /// @param seat Returning player, excluded from occupancy tests.
        /// @param feet Last position resolved by the server.
        /// @return The same landing adjusted to the floor, or no value if it is obstructed.
        std::optional<Vector> Reenter(black::World& world, std::uint8_t seat, const Vector& feet);

        /// @param world Loaded world after restoring control.
        /// @param helper Teammate being joined.
        /// @param start Position returned by Landing during the same update.
        void Move(black::World& world, const Player& helper, const black::Vector4& start);

        /// Forgets pending placement and the old level's trail.
        void Reset() noexcept;

    private:
        /// @return Whether collision queries can use the reusable title argument block.
        bool Prepare();

        /// Reused title arguments for the aligned collision and placement routines.
        struct Arguments
        {
            black::WorldHit Hit;  ///< Nearest surface.
            black::Vector4 Start; ///< Segment start or character destination.
            black::Vector4 End;   ///< Segment end.
        };

        /// @param world Active mission.
        /// @param from One end of the segment.
        /// @param to Other end of the segment.
        /// @return Whether BLACK found a surface.
        bool Trace(black::World& world, const Vector& from, const Vector& to);
        /// @param world Active mission.
        /// @param reference Standing player.
        /// @param target Candidate feet, adjusted to the ground on success.
        /// @param seat Seat being moved.
        /// @return True for an unoccupied position reachable from the player.
        bool Clear(black::World& world, const Vector& reference, Vector& target, std::uint8_t seat);

        Travel& travel;                         ///< Current boundary.
        API& network;                           ///< Borrowed party state.
        foundry::GPointer<void> allocation;     ///< Collision scratch backing store.
        foundry::GPointer<Arguments> arguments; ///< One aligned block for the title lifetime.
        std::array<Vector, 12> trail = {};      ///< Recent walkable positions of the host.
        std::size_t points = 0;                 ///< Next trail entry.
        std::uint8_t generation = 0;            ///< Host attempt.
        std::uint8_t unit = 0;                  ///< Active unit.
    };
}
