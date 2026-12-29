#include <multiplayer/platform/Console.hpp>

#include <cerrno>
#include <poll.h>
#include <unistd.h>

namespace multiplayer::platform
{
    std::size_t Console::Read(std::span<char> output) noexcept
    {
        pollfd input = { STDIN_FILENO, POLLIN, 0 };
        const auto ready = poll(&input, 1, 0);
        if (ready <= 0)
            return 0;
        if (!(input.revents & POLLIN))
        {
            closed = true;
            return 0;
        }
        // Avoid stopping a background job sharing a controlling terminal.
        if (isatty(input.fd) && tcgetpgrp(input.fd) != getpgrp())
            return 0;
        const auto count = read(input.fd, output.data(), output.size());
        if (count > 0)
            return static_cast<std::size_t>(count);
        closed = !count || (errno != EAGAIN && errno != EINTR);
        return 0;
    }
}
