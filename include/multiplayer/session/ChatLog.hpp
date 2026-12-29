#pragma once

#include <multiplayer/protocol/Chat.hpp>

#include <algorithm>
#include <array>
#include <string>

namespace multiplayer::session
{
    using Audience = std::array<std::uint32_t, Capacity>; ///< Session IDs visible when a draft was opened.

    /// Result of submitting a draft on the local title thread.
    enum class ChatResult
    {
        Sent,     ///< Message or operator order submitted.
        Local,    ///< Command handled locally.
        Rejected, ///< Keep the draft for correction.
    };

    /// One display line. The label is frozen before its seat can be reused.
    struct ChatLine
    {
        /// Attribution and scope of this line.
        enum class Style
        {
            Squad,    ///< Visible to everyone.
            Incoming, ///< Direct message to this participant.
            Outgoing, ///< Confirmed direct message from this participant.
            Notice,   ///< Local command output or diagnostic.
        };

        std::uint64_t Time = 0;     ///< Arrival in session milliseconds.
        Style Kind = Style::Notice; ///< Distinguishes local notices from attributed player text.
        std::string Name;           ///< Sender for incoming messages, recipient for outgoing whispers.
        std::string Text;           ///< Printable UTF-8 line.
    };

    /// Per-connection flood control. Charge the sender before any fan-out.
    struct ChatBudget
    {
        static constexpr unsigned Cost = 1000;      ///< One message per second after the burst.
        static constexpr unsigned Burst = 4 * Cost; ///< Up to four immediate messages.
        std::uint64_t Updated = 0;                  ///< Last accounting time.
        unsigned Credit = Burst;                    ///< Milliseconds of credit.

        /// @param now Monotonic session time.
        /// @return Whether one more line is allowed now.
        bool Spend(std::uint64_t now) noexcept
        {
            if (now > Updated)
            {
                Credit += static_cast<unsigned>(std::min<std::uint64_t>(now - Updated, Burst - Credit));
                Updated = now;
            }
            if (Credit < Cost)
                return false;
            Credit -= Cost;
            return true;
        }
    };

    /// A small room-local transcript and local ignore list. No chat is persisted.
    class MULTIPLAYER_API ChatLog
    {
    public:
        static constexpr std::size_t Lines = 32; ///< Hard history bound.

        /// @param age Zero for the most recent message.
        /// @return Line valid until the next change, or null beyond the retained history.
        const ChatLine* Get(std::size_t age) const noexcept
        {
            return age < count ? &lines[(next + Lines - age - 1) % Lines] : nullptr;
        }

    private:
        friend class Session;

        /// @param now Local arrival time.
        /// @param text Validated text or local command output.
        /// @param kind Display style.
        /// @param name Snapshot of the player's label.
        void Append(std::uint64_t now, std::string_view text, ChatLine::Style kind = ChatLine::Style::Notice, std::string_view name = {});

        Audience muted{};                  ///< Ignore only these occupants, never replacement players.
        std::array<ChatLine, Lines> lines; ///< Bounded history, reusing each line's storage.
        std::size_t count = 0;             ///< Valid entries.
        std::size_t next = 0;              ///< Next insertion position.
    };
}
