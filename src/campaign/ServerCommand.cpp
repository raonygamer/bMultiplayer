#include <multiplayer/campaign/ServerCommand.hpp>

#include <multiplayer/campaign/Stage.hpp>

#include <charconv>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param line Remaining input, advanced over one word and following whitespace.
        /// @return Command or argument without surrounding whitespace.
        std::string_view Word(std::string_view& line) noexcept
        {
            const auto begin = line.find_first_not_of(" \t");
            if (begin == line.npos)
            {
                line = {};
                return {};
            }
            line.remove_prefix(begin);
            const auto end = line.find_first_of(" \t");
            const auto word = line.substr(0, end);
            line.remove_prefix(word.size());
            return word;
        }

        /// @param argument A single token.
        /// @return Unsigned decimal value if the entire token parses.
        std::optional<unsigned> Number(std::string_view argument) noexcept
        {
            if (argument.empty())
                return {};
            unsigned value = 0;
            const auto end = argument.data() + argument.size();
            const auto result = std::from_chars(argument.data(), end, value);
            if (result.ec != std::errc() || result.ptr != end)
                return {};
            return value;
        }
    }

    std::optional<ServerCommand> ServerCommand::Parse(std::string_view line) noexcept
    {
        ServerCommand command;
        const auto name = Word(line);
        if (name == "start")
        {
            command.Type = CommandType::Start;
            if (const auto arg = Word(line); !arg.empty())
            {
                command.Level = Number(arg);
                if (!command.Level || !ValidStage(*command.Level, 1))
                    return {};
                if (const auto mode = Word(line); !mode.empty())
                {
                    command.Difficulty = Number(mode);
                    if (!command.Difficulty || *command.Difficulty > 3)
                        return {};
                }
            }
        }
        else if (name == "op" || name == "deop" || name == "kick" || name == "ban")
        {
            const auto slot = Number(Word(line));
            if (!slot || !*slot || *slot >= Capacity)
                return {};
            if (name == "op" || name == "deop")
                command.Type = name == "op" ? CommandType::Grant : CommandType::Revoke;
            else
                command.Type = name == "kick" ? CommandType::Kick : CommandType::Ban;
            command.Slot = static_cast<std::uint8_t>(*slot);
        }
        else if (name == "unban")
        {
            const auto key = foundry::network::Fingerprint::Parse(Word(line));
            if (!key)
                return {};
            command.Key = *key;
            command.Type = CommandType::Unban;
        }
        else if (name == "bans")
            command.Type = CommandType::Bans;
        else if (name == "invite")
            command.Type = CommandType::Invite;
        else if (name == "retry")
            command.Type = CommandType::Retry;
        else if (name == "restart")
            command.Type = CommandType::Restart;
        else if (name == "lobby")
            command.Type = CommandType::Lobby;
        else if (name == "players")
            command.Type = CommandType::Players;
        else if (name == "status")
            command.Type = CommandType::Status;
        else if (name != "help")
            return {};
        if (!Word(line).empty())
            return {};
        return command;
    }
}
