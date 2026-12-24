#pragma once

#include <multiplayer/API.hpp>

#include <foundry/events/Event.hpp>

namespace multiplayer
{
    /// Sent on the guest's title thread before following a different host load.
    /// Subscribers can wait for matching host values without blocking the game or socket.
    struct MissionJoining final : foundry::events::EventOf<MissionJoining>
    {
        static constexpr std::string_view Name = "bmultiplayer.mission-joining"; ///< Foundry event name.

        /// @param host Authoritative sample for the destination.
        /// @param final Last opportunity to prepare before using local defaults.
        MissionJoining(const Player& host, bool final) noexcept :
            Host(host),
            Final(final)
        {
        }

        const Player& Host; ///< Borrowed only for this callback.
        bool Final;         ///< No further delay is permitted.
        bool Defer = false; ///< Set to wait for another update. Never clear another subscriber's request.
    };
}
