#pragma once

#include <multiplayer/API.hpp>

#include <foundry/network/Identity.hpp>

#include <optional>

namespace multiplayer::campaign
{
    /// Local operator commands. Only the four mission decisions can be delegated to a player.
    enum class CommandType : std::uint8_t
    {
        Start,   ///< Start a selected or queued mission.
        Retry,   ///< Continue from the current checkpoint.
        Restart, ///< Replay the current mission from the start.
        Lobby,   ///< Stop the mission and wait for an operator.
        Players, ///< List active seats and names.
        Status,  ///< Report mission and queue.
        Grant,   ///< Authorize one connected player.
        Revoke,  ///< Revoke a grant.
        Invite,  ///< Show the protected connection link on this terminal.
        Kick,    ///< Disconnect a player and stop automatic guest retries.
        Ban,     ///< Block the authenticated player's installation.
        Bans,    ///< Show the saved server bans.
        Unban,   ///< Restore admission for a specific key.
        Help,    ///< Display console syntax.
    };

    /// Parsed command. Guest messages never contain terminal text.
    struct MULTIPLAYER_API ServerCommand
    {
        CommandType Type = CommandType::Help; ///< Command to execute.
        std::optional<unsigned> Level;        ///< Optional disc ID on start.
        std::optional<unsigned> Difficulty;   ///< Optional difficulty on start.
        std::uint8_t Slot = Unassigned;       ///< Player to moderate.
        foundry::network::Fingerprint Key;    ///< Exact key requested by unban.

        /// @param line A whole line from the dedicated server's standard input.
        /// @return Valid command, or empty on any unrecognized or out-of-range argument.
        static std::optional<ServerCommand> Parse(std::string_view line) noexcept;
    };
}
