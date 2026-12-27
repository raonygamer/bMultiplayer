#pragma once

#include <multiplayer/Export.hpp>

#include <array>
#include <span>
#include <string_view>

namespace multiplayer::platform
{
    /// Bounded, nonblocking terminal input for a local dedicated server.
    class MULTIPLAYER_API Console
    {
    public:
        /// Write one requested connection link to the local console, outside the runtime logger.
        /// @param link Validated link without control characters.
        static void Share(std::string_view link);

        /// @return One complete command, borrowed until the next call, or empty on no input.
        std::string_view Poll() noexcept;
        /// @param input Next local input byte.
        /// @return A whole line when terminated. Oversized lines are discarded up to the next newline.
        std::string_view Feed(char input) noexcept;

    private:
        /// @param output Available buffer.
        /// @return Number of bytes immediately available on standard input.
        std::size_t Read(std::span<char> output) noexcept;

        std::array<char, 256> buffer = {}; ///< Most recent read.
        std::array<char, 128> line = {};   ///< Partial command.
        std::size_t offset = 0;            ///< Next byte to process.
        std::size_t end = 0;               ///< One past the last byte read.
        std::size_t length = 0;            ///< Number of valid command bytes.
        bool discard = false;              ///< Ignore through newline after malformed input.
        bool closed = false;               ///< No further reads after end of file.
    };
}
