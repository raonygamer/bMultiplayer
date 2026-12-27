#include <multiplayer/campaign/ActionWindow.hpp>

#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::campaign
{
    bool ActionWindow::Accept(std::uint32_t participant, std::uint64_t now, std::uint32_t interval, std::uint64_t id) noexcept
    {
        if (!participant || (id && (id >> 32) != participant))
            return false;
        const auto serial = static_cast<std::uint32_t>(id);
        if (participant == owner)
        {
            if (now < accepted || now - accepted < interval)
                return false;
            if (id && tracked && !protocol::IsNewer(serial, sequence))
                return false;
        }
        else
        {
            owner = participant;
            tracked = false;
        }
        accepted = now;
        if (id)
        {
            sequence = serial;
            tracked = true;
        }
        return true;
    }
}
