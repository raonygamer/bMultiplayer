#include <multiplayer/campaign/Events.hpp>

namespace multiplayer::campaign
{
    Event::Event(Operation kind) noexcept
    {
        Data[4] = static_cast<std::uint8_t>(kind);
    }

    Operation Event::Type() const noexcept
    {
        return static_cast<Operation>(Data[4]);
    }

    void Event::Address(std::uint8_t slot, std::uint8_t load) noexcept
    {
        switch (Type())
        {
        case Operation::Item:
        case Operation::Crossing:
        case Operation::Impact:
            Data[9] = load;
            break;
        case Operation::Objective:
        case Operation::Flow:
            protocol::Write(Data, 18, static_cast<std::uint16_t>(load));
            break;
        case Operation::Prop:
        case Operation::Projectile:
        case Operation::Melee:
            Data[9] = load;
            Data[21] = 1;
            break;
        case Operation::Death:
            // This record is reused for each recipient. Never carry a previous
            // recipient's score flag into the next copy.
            Data[18] = load;
            Data[20] = (Data[20] & ~Credit) | Stamped;
            if (Data[9] == slot)
                Data[20] |= Credit;
            break;
        }
    }

    bool Event::Targets(std::uint8_t load) const noexcept
    {
        // Original BKCO records do not always specify a recipient generation.
        switch (Type())
        {
        case Operation::Item:
        case Operation::Crossing:
        case Operation::Impact:
            return Data[9] == load;
        case Operation::Objective:
        case Operation::Flow: {
            const auto target = protocol::Read<std::uint16_t>(Data, 18);
            return target == 0xFFFF || target == load;
        }
        case Operation::Prop:
        case Operation::Projectile:
        case Operation::Melee:
            return !Data[21] || Data[9] == load;
        case Operation::Death:
            return !(Data[20] & Stamped) || Data[18] == load;
        }
        return false;
    }

    std::uint8_t Event::Actor() const noexcept
    {
        return Data[8];
    }

    std::uint64_t Event::ID() const noexcept
    {
        return protocol::Read<std::uint64_t>(Data, 10);
    }
}
