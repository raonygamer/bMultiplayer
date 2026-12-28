#include <multiplayer/protocol/Chat.hpp>

#include <foundry/text/UTF8.hpp>
#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::protocol
{
    bool Chat::Valid(std::string_view text) noexcept
    {
        if (text.empty() || text.size() > Limit || text.front() == ' ' || text.back() == ' ')
            return false;
        std::size_t count = 0;
        while (!text.empty())
        {
            const auto before = text.size();
            const auto code = foundry::text::NextCodePoint(text);
            if (!Printable(code) || before - text.size() != (code <= 0x7Fu ? 1u : 2u) || ++count > Length)
                return false;
        }
        return true;
    }

    std::optional<Chat> Chat::Decode(Bytes data, bool relay) noexcept
    {
        const auto offset = relay ? AddressSize * 2 : AddressSize;
        if (data.size() <= offset || data.size() > offset + Limit)
            return {};
        Chat result;
        if (relay)
        {
            result.Author = { data.front(), Read<std::uint32_t>(data, 1) };
            if (!result.Author.Direct() || !result.Author.Valid())
                return {};
            data = data.subspan(AddressSize);
        }
        result.Target = { data.front(), Read<std::uint32_t>(data, 1) };
        if (!result.Target.Valid() || (relay && result.Target.Slot == result.Author.Slot))
            return {};
        data = data.subspan(AddressSize);
        result.Text = { reinterpret_cast<const char*>(data.data()), data.size() };
        if (!Valid(result.Text))
            return {};
        return result;
    }

    std::size_t Chat::Encode(std::span<std::uint8_t> output) const noexcept
    {
        const auto offset = Author.Direct() ? AddressSize * 2 : AddressSize;
        if (!Author.Valid() || !Target.Valid() || (Author.Direct() && Target.Slot == Author.Slot) ||
            !Valid(Text) || output.size() < offset + Text.size())
            return 0;
        if (Author.Direct())
        {
            output.front() = Author.Slot;
            Write(output, 1, Author.Participant);
            output = output.subspan(AddressSize);
        }
        output.front() = Target.Slot;
        Write(output, 1, Target.Participant);
        std::memcpy(output.data() + AddressSize, Text.data(), Text.size());
        return offset + Text.size();
    }
}
