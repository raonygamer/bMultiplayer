#include <multiplayer/session/Session.hpp>

#include <multiplayer/campaign/ServerCommand.hpp>

#include <charconv>
#include <format>

namespace multiplayer::session
{
    namespace
    {
        /// @param line Draft or remainder of a command.
        /// @return Printable span without edge spaces.
        std::string_view Trim(std::string_view line) noexcept
        {
            const auto first = line.find_first_not_of(' ');
            return first == line.npos ? std::string_view{} : line.substr(first, line.find_last_not_of(' ') - first + 1);
        }

        /// @param line Unparsed input. Advances past the word and its separator.
        /// @return A single argument.
        std::string_view Word(std::string_view& line) noexcept
        {
            const auto word = line.substr(0, line.find(' '));
            line = Trim(line.substr(word.size()));
            return word;
        }

        /// @param word Decimal seat from the local player list.
        /// @return A route number, or Unassigned on malformed input.
        std::uint8_t Seat(std::string_view word) noexcept
        {
            if (word.empty())
                return Unassigned;
            unsigned number;
            const auto end = word.data() + word.size();
            const auto [last, error] = std::from_chars(word.data(), end, number);
            return error == std::errc{} && last == end && number < Capacity ? static_cast<std::uint8_t>(number) : Unassigned;
        }
    }

    bool Session::IsMuted(std::uint8_t slot) const noexcept
    {
        return slot < Capacity && chat.muted[slot] && chat.muted[slot] == peers[slot].ID;
    }

    bool Session::SetMuted(std::uint8_t slot, std::uint32_t participant, bool mute) noexcept
    {
        if (!participant || room.GetLocalPlayer() >= Capacity || slot == room.Local || slot >= Capacity ||
            !(room.Members & room.Playable() & (1u << slot)) || peers[slot].ID != participant)
            return false;
        chat.muted[slot] = mute ? participant : 0;
        if (mute)
            peers[slot].Voice.Discard();
        return true;
    }

    ChatResult Session::Submit(std::string_view text, const Audience& audience)
    {
        if (room.Local >= Capacity || !(room.Members & (1u << room.Local)) || incarnation != audience[room.Local] ||
            (room.Mode != Role::Guest && room.Mode != Role::Host))
            return ChatResult::Rejected;
        text = Trim(text);
        if (!protocol::Chat::Valid(text))
            return ChatResult::Rejected;
        if (text.starts_with("//"))
            return Say(text.substr(1), {});
        if (!text.starts_with('/'))
            return Say(text, {});
        return Command(Trim(text.substr(1)), audience);
    }

    ChatResult Session::Command(std::string_view input, const Audience& audience)
    {
        using campaign::CommandType;
        const auto reject = [&](std::string_view hint)
        {
            chat.Append(now, hint);
            return ChatResult::Rejected;
        };
        const auto current = [&](std::uint8_t seat)
        {
            return seat < Capacity && seat != room.Local && audience[seat] &&
                   (room.Members & (1u << seat)) && peers[seat].ID == audience[seat];
        };
        auto args = input;
        std::string verb(Word(args));
        for (auto& letter : verb)
            if (letter >= 'A' && letter <= 'Z')
                letter += 'a' - 'A';

        if (verb == "clear" && args.empty())
        {
            chat.count = chat.next = 0;
            return ChatResult::Local;
        }
        if (verb == "w" || verb == "mute" || verb == "unmute")
        {
            const auto slot = Seat(Word(args));
            if (!current(slot))
                return reject("CHECK THE SEAT WITH /PLAYERS");
            if (verb == "w")
                return args.empty() ? reject("/W SEAT MESSAGE") : Say(args, { slot, audience[slot] });
            if (!args.empty())
                return reject("/MUTE SEAT   /UNMUTE SEAT");
            const bool mute = verb == "mute";
            if (!SetMuted(slot, audience[slot], mute))
                return reject("CHECK THE SEAT WITH /PLAYERS");
            chat.Append(now, std::format("{} {}", mute ? "MUTED" : "UNMUTED", Label(slot)));
            return ChatResult::Local;
        }
        if (verb == "players" && args.empty())
        {
            for (std::uint8_t i = 0; i < Capacity; ++i)
                if (room.Members & (1u << i))
                    chat.Append(now, std::format("{}{}{}{}", Label(i), !i ? "  HOST" : "", i == room.Local ? "  YOU" : "", IsMuted(i) ? "  MUTED" : ""));
            return ChatResult::Local;
        }
        if ((verb.empty() || verb == "help") && args.empty())
        {
            chat.Append(now, "/PLAYERS   /W SEAT MESSAGE   /CLEAR");
            chat.Append(now, "/MUTE SEAT   /UNMUTE SEAT");
            if (room.Mode == Role::Host)
                chat.Append(now, "/KICK SEAT   /BAN SEAT");
            else if (room.Dedicated && room.Control.Operator)
                chat.Append(now, "/START [LEVEL] [DIFFICULTY]   /RETRY   /RESTART   /LOBBY");
            return ChatResult::Local;
        }
        // Only typed local commands reach this parser. Mission orders retain
        // their existing generation and operator validation on the server.
        const auto command = campaign::ServerCommand::Parse(std::format("{} {}", verb, args));
        if (!command)
            return reject("INVALID COMMAND OR ARGUMENTS   /HELP");
        if (command->Type == CommandType::Kick || command->Type == CommandType::Ban)
        {
            if (room.Mode != Role::Host)
                return reject("HOST ONLY");
            const auto slot = command->Slot;
            if (!current(slot))
                return reject("CHECK THE SEAT WITH /PLAYERS");
            const auto name = Label(slot);
            const bool ban = command->Type == CommandType::Ban;
            if (!Remove(slot, audience[slot], ban))
                return reject(ban ? "BAN REQUIRES AN AUTHENTICATED PLAYER KEY" : "PLAYER UNAVAILABLE");
            chat.Append(now, std::format("{} {}", ban ? "BANNED" : "KICKED", name));
            return ChatResult::Local;
        }

        Order order;
        switch (command->Type)
        {
        case CommandType::Start:
            order.Level = static_cast<std::uint8_t>(command->Level.value_or(room.Control.Level));
            order.Difficulty = static_cast<std::uint8_t>(command->Difficulty.value_or(room.Control.Difficulty));
            break;
        case CommandType::Retry:
            order.Action = Decision::Retry;
            break;
        case CommandType::Restart:
            order.Action = Decision::Restart;
            break;
        case CommandType::Lobby:
            order.Action = Decision::Lobby;
            break;
        default:
            return reject("SERVER CONSOLE ONLY");
        }
        if (!room.Dedicated || !room.Control.Operator)
            return reject("DEDICATED SERVER OPERATOR ONLY");
        if (!Request(order))
            return reject("ORDER NOT SENT");
        chat.Append(now, "ORDER SENT TO SERVER");
        return ChatResult::Sent;
    }
}
