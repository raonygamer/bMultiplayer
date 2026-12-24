#pragma once

#include <multiplayer/API.hpp>

#include <foundry/black/Collision.hpp>
#include <foundry/black/Game.hpp>

namespace multiplayer::campaign
{
    /// Safe placement after late joins, checkpoints and revives.
    class Rally
    {
    public:
        /// @param party Current session.
        explicit Rally(API& party);

        /// @param local Latest player state.
        /// @param world Ready mission.
        /// @param now Monotonic milliseconds.
        void Update(const Player& local, black::World& world, std::uint64_t now);

        /// @param world Ready mission.
        /// @param helper Player to rejoin in this unit.
        /// @return True after placing the local character.
        bool Place(black::World& world, const Player& helper);

        /// Forgets pending placement and the old level's trail.
        void Reset() noexcept;

    private:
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
        /// @return True for an unoccupied position reachable from the player.
        bool Clear(black::World& world, const Vector& reference, Vector& target);

        API& network;                           ///< Borrowed party state.
        foundry::GPointer<Arguments> arguments; ///< One aligned block for the title lifetime.
        std::array<Vector, 12> trail = {};      ///< Recent walkable positions of the host.
        std::size_t points = 0;                 ///< Next trail entry.
        std::uint32_t owner = 0;                ///< Host incarnation.
        std::uint64_t retry = 0;                ///< Rate limit for blocked landings.
        std::uint8_t generation = 0;            ///< Last observed host mission load.
        std::uint8_t unit = 0;                  ///< Unit occupied by the trail.
        std::uint8_t attempts = 0;              ///< Stop searching once the guest has had time to move.
        bool pending = false;                   ///< Awaiting local mission readiness.
    };
}
