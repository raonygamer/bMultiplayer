#include <multiplayer/platform/Console.hpp>

#include <cstdio>

namespace multiplayer::platform
{
    void Console::Share(std::string_view link)
    {
        if (link.empty() || link.find_first_of("\r\n") != link.npos)
            return;
        std::fwrite(link.data(), 1, link.size(), stdout);
        std::fputc('\n', stdout);
        std::fflush(stdout);
    }

    std::string_view Console::Poll() noexcept
    {
        if (offset == end && !closed)
        {
            offset = 0;
            end = Read(buffer);
        }
        while (offset < end)
        {
            if (const auto command = Feed(buffer[offset++]); !command.empty())
                return command;
        }
        return {};
    }

    std::string_view Console::Feed(char input) noexcept
    {
        if (input == '\r' || input == '\n')
        {
            const std::string_view result(line.data(), discard ? 0 : length);
            length = 0;
            discard = false;
            return result;
        }
        if (input == '\b' || input == 127)
        {
            if (length)
                --length;
            return {};
        }
        if (length >= line.size() || (input < ' ' && input != '\t'))
            discard = true;
        if (!discard)
            line[length++] = input;
        return {};
    }
}
