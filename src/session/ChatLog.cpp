#include <multiplayer/session/Session.hpp>

#include <format>

namespace multiplayer::session
{
    using namespace protocol;

    void ChatLog::Append(std::uint64_t now, std::string_view text, ChatLine::Style kind, std::string_view name)
    {
        auto& line = lines[next];
        line.Name.assign(name);
        line.Text.assign(text);
        line.Kind = kind;
        line.Time = now;
        count = std::min(Lines, count + 1);
        next = (next + 1) % Lines;
    }

    Audience Session::GetAudience() const noexcept
    {
        Audience audience{};
        for (std::uint8_t i = 0; i < Capacity; ++i)
            if (room.Members & (1u << i))
                audience[i] = peers[i].ID;
        return audience;
    }

    std::string Session::Label(std::uint8_t slot) const
    {
        const auto& field = slot == room.Local ? nickname : peers[slot].Pose.Name;
        std::string result = std::format("[{}] ", slot);
        for (const auto c : field)
        {
            if (!c || result.size() == 22)
                break;
            if (c >= ' ' && c <= '~' && c != '[' && c != ']')
                result += c;
        }
        if (result.find_first_not_of(' ', 4) == std::string::npos)
            result += "PLAYER";
        return result;
    }

    void Session::Display(const Chat& message)
    {
        const auto source = message.Author.Slot;
        if (chat.muted[source] == message.Author.Participant)
            return;
        const bool direct = message.Target.Direct();
        const bool outgoingMessage = direct && source == room.Local;
        const auto style = outgoingMessage ? ChatLine::Style::Outgoing : direct ? ChatLine::Style::Incoming
                                                                                : ChatLine::Style::Squad;
        auto label = Label(outgoingMessage ? message.Target.Slot : source);
        if (direct)
            label.insert(0, outgoingMessage ? "TO " : "FROM ");
        chat.Append(now, message.Text, style, label);
    }

    bool Session::Relay(const Chat& message)
    {
        const auto& to = message.Target;
        const auto source = message.Author.Slot;
        if (room.Mode != Role::Host || !message.Author.Valid() || !message.Author.Direct() ||
            !(room.Members & (1u << source)) || peers[source].ID != message.Author.Participant || !to.Valid() ||
            (to.Direct() && (!(room.Members & (1u << to.Slot)) || peers[to.Slot].ID != to.Participant || to.Slot == source)))
            return false;
        // Admission can finish between two 30 Hz replication ticks. The roster
        // must precede a message from a new player on the same reliable stream.
        if (to.Direct())
        {
            if ((source && !FlushRoster(source)) || (to.Slot && !FlushRoster(to.Slot)))
                return false;
        }
        else if (rosterPending)
        {
            for (std::uint8_t i = 1; i < Capacity; ++i)
                if (rosterPending & (1u << i))
                    FlushRoster(i);
        }
        const auto length = message.Encode(outgoing);
        if (!length)
            return false;
        // Deliver a whisper to its intended recipient before confirming it.
        // Remote-to-remote whispers never become host HUD or console lines.
        if (to.Direct())
        {
            if (to.Slot && !Transmit(to.Slot, Kind::Chat, length))
                return false;
            if (!source || !to.Slot)
                Display(message);
            if (source)
                Transmit(source, Kind::Chat, length);
            return true;
        }
        for (std::uint8_t i = 1; i < Capacity; ++i)
            if ((room.Members & ~rosterPending) & (1u << i))
                Transmit(i, Kind::Chat, length);
        if (!room.IsDedicatedServer())
            Display(message);
        return true;
    }

    void Session::ReceiveChat(const Header& header, Bytes body)
    {
        const auto source = static_cast<std::uint8_t>(header.Route & 15);
        const bool relay = header.Type == Kind::Chat;
        auto& peer = peers[source];
        if ((peer.LastLine && !IsNewer(header.Sequence, *peer.LastLine)) ||
            (relay ? room.Mode != Role::Guest || source : room.Mode != Role::Host || !source))
            return;
        auto message = Chat::Decode(body, relay);
        if (!message)
            return;
        peer.LastLine = header.Sequence;
        if (!relay)
        {
            if (!peer.Budget.Spend(now))
                return;
            message->Author = { source, peer.ID };
            Relay(*message);
            return;
        }
        const auto sender = message->Author.Slot;
        const auto& to = message->Target;
        if (!(room.Members & (1u << sender)) || peers[sender].ID != message->Author.Participant ||
            (to.Direct() && ((sender != room.Local && to.Slot != room.Local) || peers[to.Slot].ID != to.Participant)))
            return;
        Display(*message);
    }

    ChatResult Session::Say(std::string_view text, Addressee target)
    {
        if (!Chat::Valid(text))
        {
            chat.Append(now, "CHECK MESSAGE LENGTH AND CHARACTERS");
            return ChatResult::Rejected;
        }
        if (!peers[room.Local].Budget.Spend(now))
        {
            chat.Append(now, "WAIT BEFORE SENDING ANOTHER MESSAGE");
            return ChatResult::Rejected;
        }
        if (room.Mode == Role::Host)
        {
            if (Relay({ { room.Local, incarnation }, target, text }))
                return ChatResult::Sent;
        }
        else
        {
            const auto size = Chat{ {}, target, text }.Encode(outgoing);
            if (size && Transmit(0, Kind::Say, size))
                return ChatResult::Sent;
        }
        chat.Append(now, "MESSAGE NOT SENT");
        return ChatResult::Rejected;
    }
}
