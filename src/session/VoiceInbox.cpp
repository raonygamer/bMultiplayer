#include <multiplayer/session/VoiceInbox.hpp>

#include <multiplayer/protocol/Packet.hpp>

#include <algorithm>

namespace multiplayer::session
{
    bool VoiceInbox::Accept(std::uint32_t serial, Bytes payload, std::uint64_t now, bool listen) noexcept
    {
        // One packet per 20 ms plus short bursts when the game or transport batches frames.
        if (payload.empty() || payload.size() > protocol::Voice::Limit || (budget > now && budget - now >= 160))
            return false;
        if (!seen || protocol::IsNewer(serial, latest))
        {
            const auto advance = serial - latest;
            seen = advance >= 16 ? 1u : ((seen << advance) | 1u);
            latest = serial;
        }
        else
        {
            const auto age = latest - serial;
            if (age >= 16 || (seen & (1u << age)))
                return false;
            seen |= 1u << age;
        }
        budget = std::max(budget, now) + 20;
        if (listen)
        {
            auto& frame = queue[next++ % queue.size()];
            frame.Serial = serial;
            frame.Size = static_cast<std::uint8_t>(payload.size());
            std::ranges::copy(payload, frame.Data.begin());
            if (count < queue.size())
                ++count;
        }
        return true;
    }

    std::optional<protocol::Voice> VoiceInbox::Take() noexcept
    {
        if (!count)
            return {};
        const auto& frame = queue[(next - count) % queue.size()];
        --count;
        return frame;
    }
}
