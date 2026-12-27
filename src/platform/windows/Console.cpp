#include <multiplayer/platform/Console.hpp>

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>

#include <algorithm>

namespace multiplayer::platform
{
    std::size_t Console::Read(std::span<char> output) noexcept
    {
        const auto input = GetStdHandle(STD_INPUT_HANDLE);
        if (!input || input == INVALID_HANDLE_VALUE)
        {
            closed = true;
            return 0;
        }
        DWORD available = 0;
        if (GetNumberOfConsoleInputEvents(input, &available))
        {
            if (!available)
                return 0;
            std::array<INPUT_RECORD, 32> events = {};
            DWORD received = 0;
            const auto count = std::min<DWORD>(available, static_cast<DWORD>(std::min(events.size(), output.size())));
            if (!ReadConsoleInputW(input, events.data(), count, &received))
                return 0;
            std::size_t used = 0;
            for (DWORD i = 0; i < received; ++i)
            {
                const auto& key = events[i].Event.KeyEvent;
                if (events[i].EventType != KEY_EVENT || !key.bKeyDown || !key.uChar.UnicodeChar)
                    continue;
                output[used++] = key.uChar.UnicodeChar <= 127 ? static_cast<char>(key.uChar.UnicodeChar) : '\0';
            }
            if (used)
            {
                DWORD written = 0;
                WriteConsoleA(GetStdHandle(STD_OUTPUT_HANDLE), output.data(), static_cast<DWORD>(used), &written, nullptr);
            }
            return used;
        }
        if (GetFileType(input) == FILE_TYPE_PIPE)
        {
            if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr))
                closed = true;
            if (!available)
                return 0;
        }
        else if (GetFileType(input) == FILE_TYPE_DISK)
            available = static_cast<DWORD>(output.size());
        else
        {
            closed = true;
            return 0;
        }
        DWORD count = 0;
        if (!ReadFile(input, output.data(), std::min<DWORD>(available, static_cast<DWORD>(output.size())), &count, nullptr) || !count)
            closed = true;
        return count;
    }
}
