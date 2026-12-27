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
        case Operation::Wound:
        case Operation::Treat:
        case Operation::Revive:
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
        switch (Type())
        {
        case Operation::Item:
        case Operation::Wound:
        case Operation::Treat:
        case Operation::Revive:
        case Operation::Crossing:
        case Operation::Impact:
            return Data[9] == load;
        case Operation::Objective:
        case Operation::Flow:
            return protocol::Read<std::uint16_t>(Data, 18) == load;
        case Operation::Prop:
        case Operation::Projectile:
        case Operation::Melee:
            return Data[21] == 1 && Data[9] == load;
        case Operation::Death:
            return (Data[20] & Stamped) && Data[18] == load;
        }
        return false;
    }

    bool Event::Authorized(std::uint8_t source, std::uint8_t receiver) const noexcept
    {
        if (source >= Capacity || receiver >= Capacity || source == receiver || Actor() >= Capacity || Actor() == receiver)
            return false;
        if (source)
        {
            if (receiver || Actor() != source)
                return false;
            switch (Type())
            {
            case Operation::Item:
            case Operation::Treat:
            case Operation::Crossing:
            case Operation::Melee:
            case Operation::Projectile:
                return true;
            default:
                return false;
            }
        }
        // The server preserves a guest's slot when it forwards an accepted action.
        if (Type() == Operation::Revive || Type() == Operation::Wound)
            return !Actor();
        return Type() >= Operation::Death && Type() <= Operation::Item && Type() != Operation::Crossing;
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
