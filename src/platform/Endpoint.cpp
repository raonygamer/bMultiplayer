#include <multiplayer/platform/Endpoint.hpp>

#include <charconv>
#include <format>

namespace multiplayer::platform
{
    bool Endpoint::Parse(std::string_view text) noexcept
    {
        decltype(Address) bytes = {};
        for (std::size_t i = 0; i < bytes.size(); ++i)
        {
            const auto dot = text.find('.');
            const auto part = text.substr(0, dot);
            if (part.empty() || part.size() > 3 || (dot == text.npos) != (i + 1 == bytes.size()))
                return false;
            const auto* end = part.data() + part.size();
            const auto [next, error] = std::from_chars(part.data(), end, bytes[i]);
            if (next != end || error != std::errc())
                return false;
            if (dot != text.npos)
                text.remove_prefix(dot + 1);
        }
        Address = bytes;
        return true;
    }

    std::string Endpoint::Text() const
    {
        return std::format("{}.{}.{}.{}", Address[0], Address[1], Address[2], Address[3]);
    }
}
