#include <multiplayer/campaign/Scorecard.hpp>

namespace multiplayer::campaign
{
    Scorecard::Scorecard(API& service) noexcept :
        network(service)
    {
    }

    Score* Scorecard::Find(std::uint8_t slot) noexcept
    {
        const auto room = network.GetRoom();
        if (room.Mode != Role::Host || slot < room.FirstPlayer() || slot >= room.RouteLimit() || !(room.Members & (1u << slot)))
            return nullptr;
        if (!slot)
            return &players.back().Bind(server);
        const auto member = network.GetMember(slot);
        if (!member.ID || member.Index >= Member::Limit)
            return nullptr;
        return &players[member.Index].Bind(member.ID);
    }

    void Scorecard::Update(const Player& local) noexcept
    {
        const auto room = network.GetRoom();
        const auto owner = network.GetParticipant(0);
        if (!local.Ready || !owner)
            return;
        if (owner != server || local.Load != load || local.Level != level)
        {
            if (!retry || owner != server || local.Level != level)
                players = {};
            else
                for (auto& entry : players)
                    entry.Down = false;
            server = owner;
            level = local.Level;
            load = local.Load;
            retry = finished = false;
        }
        if (room.Mode != Role::Host || finished)
            return;
        for (auto slot = room.FirstPlayer(); slot < room.RouteLimit(); ++slot)
        {
            const auto* player = slot ? network.GetPlayer(slot) : &local;
            if (player && player->Ready && !player->Joining && player->Level == level)
                if (auto* score = Find(slot))
                    score->Observe(player->Down);
        }
    }

    void Scorecard::Kill(std::uint8_t slot) noexcept
    {
        if (!finished && server && server == network.GetParticipant(0))
            if (auto* score = Find(slot))
                score->Kill();
    }

    void Scorecard::Continue() noexcept
    {
        retry = true;
    }

    void Scorecard::Capture(protocol::MissionResult& result) noexcept
    {
        const auto room = network.GetRoom();
        for (auto slot = room.FirstPlayer(); slot < room.RouteLimit(); ++slot)
        {
            if (auto* score = Find(slot))
            {
                // A fatal hit and the last objective can occur in the same title tick.
                if (const auto* player = network.GetPlayer(slot); player && player->Ready && player->Level == level && !player->Joining)
                    score->Observe(player->Down);
                result.Team[slot] = { network.GetParticipant(slot), score->Kills, score->Deaths };
            }
        }
        Finish(result);
    }

    void Scorecard::Finish(const protocol::MissionResult& result) noexcept
    {
        if (finished)
            return;
        final = result;
        names = {};
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto id = final.Team[slot].Participant;
            if (id && id == network.GetParticipant(slot))
                if (const auto* player = network.GetSample(slot))
                    names[slot] = player->Name;
        }
        finished = true;
    }

    const protocol::MissionResult* Scorecard::GetResult() const noexcept
    {
        return finished && server && server == network.GetParticipant(0) && network.GetRoom().Local < Capacity ? &final : nullptr;
    }

    std::string_view Scorecard::GetName(std::uint8_t slot) const noexcept
    {
        return slot < Capacity ? std::string_view(names[slot].data()) : std::string_view{};
    }
}
