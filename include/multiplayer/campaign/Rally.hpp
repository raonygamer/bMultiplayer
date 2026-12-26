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

        /// @param local Latest player state.
        /// @param world Ready mission.
        /// @param now Monotonic milliseconds.
        void Update(const Player& local, black::World& world, std::uint64_t now);

        /// @param world Ready mission.
        /// @param helper Player to rejoin in this unit.
        /// @param now Monotonic milliseconds.
        /// @return True after placing the local character.
        bool Place(black::World& world, const Player& helper, std::uint64_t now);

        /// @param world Active collision scene.
        /// @param helper Partner whose position is the reference.
        /// @return Safe feet and heading towards the helper in degrees, empty while the destination is blocked or streaming.
        std::optional<black::Vector4> Landing(black::World& world, const Player& helper);

        /// @param world Loaded world after restoring control.
        /// @param helper Teammate being joined.
        /// @param start Position returned by Landing during the same update.
        /// @param now Monotonic milliseconds.
        void Move(black::World& world, const Player& helper, const black::Vector4& start, std::uint64_t now);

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

        Travel& travel;                         ///< Current boundary.
        API& network;                           ///< Borrowed party state.
        foundry::GPointer<Arguments> arguments; ///< One aligned block for the title lifetime.
        std::array<Vector, 12> trail = {};      ///< Recent walkable positions of the host.
        Vector origin = {};                     ///< Last proposed landing. Never move the guest again after they walk away.
        std::size_t points = 0;                 ///< Next trail entry.
        std::uint32_t owner = 0;                ///< Host incarnation.
        std::uint64_t retry = 0;                ///< Rate limit for blocked landings.
        std::uint8_t generation = 0;            ///< Last observed host mission load.
        std::uint8_t unit = 0;                  ///< Unit occupied by the trail.
        std::uint8_t attempts = 0;              ///< Stop searching once the guest has had time to move.
        std::uint64_t settleUntil = 0;          ///< Recheck simultaneous placements while new poses arrive.
        bool pending = false;                   ///< Awaiting local mission readiness.
    };
}
