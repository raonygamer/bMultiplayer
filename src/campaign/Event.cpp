#include <multiplayer/campaign/Events.hpp>
#include <multiplayer/protocol/Mission.hpp>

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

    std::size_t Event::Size() const noexcept
    {
        if (Type() == Operation::Projectile)
            return Data.size();
        if (Type() == Operation::Flow && Data[7] == protocol::MissionResult::Complete)
            return protocol::MissionResult::Offset + sizeof(protocol::MissionResult);
        return Type() == Operation::Motion ? Motion : Short;
    }

    void Event::Address(std::uint8_t slot, std::uint8_t load) noexcept
    {
        switch (Type())
        {
        case Operation::Item:
        case Operation::Wound:
        case Operation::Impact:
            Data[9] = load;
            break;
        case Operation::Objective:
        case Operation::Flow:
            protocol::Write(Data, 18, static_cast<std::uint16_t>(load));
            break;
        case Operation::Prop:
        case Operation::Script:
        case Operation::Motion:
        case Operation::Projectile:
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
        case Operation::Impact:
            return Data[9] == load;
        case Operation::Objective:
        case Operation::Flow:
            return protocol::Read<std::uint16_t>(Data, 18) == load;
        case Operation::Prop:
        case Operation::Script:
        case Operation::Motion:
        case Operation::Projectile:
            return Data[21] == 1 && Data[9] == load;
        case Operation::Death:
            return (Data[20] & Stamped) && Data[18] == load;
        }
        return false;
    }

    bool Event::Authorized(std::uint8_t source, std::uint8_t receiver) const noexcept
    {
        if (source >= Capacity || receiver >= Capacity || source == receiver || Actor() >= Capacity || (Actor() == receiver && Type() != Operation::Projectile))
            return false;
        if (source)
            return false;
        if (Type() == Operation::Projectile)
            return true;
        if (Type() == Operation::Wound)
            return !Actor() && Data[7] == receiver;
        return !Actor() && (Type() == Operation::Death || Type() == Operation::Prop || Type() == Operation::Motion || Type() == Operation::Script || Type() == Operation::Flow ||
                            Type() == Operation::Objective || Type() == Operation::Impact || Type() == Operation::Item);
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
