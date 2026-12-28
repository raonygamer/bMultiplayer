#pragma once

#include <multiplayer/protocol/Voice.hpp>

#include <optional>

namespace multiplayer::session
{
    /// Short title-thread queue for one admitted speaker. Reset with the occupant, never the slot.
    class MULTIPLAYER_API VoiceInbox
    {
    public:
        /// @param serial Per-speaker packet number.
        /// @param payload Validated Opus packet or end marker.
        /// @param now Session time in milliseconds.
        /// @param listen Retain accepted packets for local playback.
        /// @return Whether a new, rate-limited packet may be relayed.
        bool Accept(std::uint32_t serial, Bytes payload, std::uint64_t now, bool listen) noexcept;

        /// Discard unread voice without resetting the rate or replay checks.
        void Discard() noexcept
        {
            count = 0;
        }

        /// @return Oldest unread packet in arrival order.
        std::optional<protocol::Voice> Take() noexcept;

    private:
        std::array<protocol::Voice, 8> queue = {}; ///< At most 160 ms even if presentation stalls.
        unsigned next = 0;                         ///< Next write position.
        unsigned count = 0;                        ///< Unread frames.
        std::uint32_t latest = 0;                  ///< Most recent serial, including wrap.
        std::uint32_t seen = 0;                    ///< Small reordering window, one bit per accepted serial.
        std::uint64_t budget = 0;                  ///< Milliseconds already charged to this talker.
    };
}
