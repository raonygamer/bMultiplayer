#include <multiplayer/campaign/Recovery.hpp>

namespace multiplayer::campaign
{
    Event Recovery::Grant(std::uint32_t target, std::uint8_t slot, std::uint32_t id, bool checkpoint) noexcept
    {
        Event event(Operation::Revive);
        event.Data[7] = slot;
        protocol::Write(event.Data, 10, target);
        protocol::Write(event.Data, 14, id);
        event.Data[18] = checkpoint;
        return event;
    }

    bool Recovery::Matches(const Event& event, std::uint32_t target, std::uint32_t helper) noexcept
    {
        return event.Type() == Operation::Revive && !event.Actor() && event.Data[7] < Capacity && event.Data[18] <= 1 &&
               target && helper && target != helper && protocol::Read<std::uint32_t>(event.Data, 10) == target &&
               protocol::Read<std::uint32_t>(event.Data, 14) == helper;
    }

    void Recovery::Update(API& network, Events& events, const Player& local, unsigned completed, std::uint64_t now)
    {
        const auto server = network.GetRoom().Mode == Role::Host ? network.GetParticipant(0) : 0;
        if (owner != server || load != local.Load)
        {
            falls = {};
            load = local.Load;
            owner = server;
        }
        if (!server || !local.Ready || !local.InMission || !local.Playing)
            return;
        for (std::uint8_t i = 1; i < Capacity; ++i)
        {
            auto& fall = falls[i];
            const auto id = network.GetParticipant(i);
            const auto* patient = network.GetPlayer(i);
            if (id != fall.Patient && fall.Patient)
                fall = {};
            if (!id || !patient || !patient->Ready || patient->Joining || patient->Level != local.Level)
                continue;
            if (!patient->Down)
            {
                if (fall.Patient)
                    fall = {};
                continue;
            }
            if (network.GetSampleAge(i) > Rescue::Freshness)
                continue;
            if (!fall.Patient)
            {
                fall.Patient = id;
                fall.Unit = patient->Unit;
                fall.Completed = completed;
            }
            if (fall.Helper)
            {
                const auto* helper = network.GetPlayer(fall.Seat);
                if (helper && fall.Helper == network.GetParticipant(fall.Seat) && helper->Ready && !helper->Joining &&
                    !helper->Down && helper->Level == local.Level && helper->Unit == patient->Unit)
                    continue;
                // A grant in flight cannot be used after the selected helper has left play.
                fall.Helper = 0;
                fall.Holds = {};
            }
            const bool checkpoint = completed > fall.Completed || local.Unit > fall.Unit;
            for (std::uint8_t j = 0; j < Capacity; ++j)
            {
                auto& hold = fall.Holds[j];
                const auto* helper = network.GetPlayer(j);
                if (j == i || !helper || helper->Down || helper->Joining || !helper->Ready || helper->Level != local.Level ||
                    helper->Unit != patient->Unit || network.GetSampleAge(j) > Rescue::Freshness)
                {
                    hold = {};
                    continue;
                }
                const auto rescuer = network.GetParticipant(j);
                const bool helping = (helper->Stance & Player::Using) && Rescue::InReach(*patient, *helper);
                const bool reached = checkpoint && patient->Unit == local.Unit;
                if (!reached && !hold.Step(helping ? rescuer : 0, now))
                    continue;
                if (events.SendTo(i, Grant(id, j, rescuer, reached)))
                {
                    network.AllowRevival(i, j);
                    fall.Helper = rescuer;
                    fall.Seat = j;
                }
                break;
            }
        }
    }
}
