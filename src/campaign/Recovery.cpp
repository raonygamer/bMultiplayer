#include <multiplayer/campaign/Recovery.hpp>

namespace multiplayer::campaign
{
    void Recovery::Update(API& network, const Player& local, unsigned completed, std::uint64_t now)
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
                // The solver has yet to find a landing. A departed helper no longer qualifies.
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
                network.AllowRevival(i, j, reached);
                fall.Helper = rescuer;
                fall.Seat = j;
                break;
            }
        }
    }
}
