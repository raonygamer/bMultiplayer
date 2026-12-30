#include <multiplayer/campaign/Objectives.hpp>

#include <multiplayer/campaign/Contact.hpp>

#include <foundry/Logger.hpp>
#include <foundry/black/PickupManager.hpp>
#include <foundry/fixes/PickupPool.hpp>

#include <algorithm>
#include <map>

namespace multiplayer::campaign
{
    using foundry::fixes::PickupPool;

    using namespace black;
    using protocol::Read;
    using protocol::Write;

    namespace
    {
        constexpr std::uint8_t Terminal = 1;     ///< Advances the mission to results.
        constexpr std::uint8_t Secondary = 0x3C; ///< Actions a guest can collect for the team.

        /// @param world Current mission.
        /// @return The bounded objective table or an empty span before loading.
        std::span<Objective> Rows(const World& world)
        {
            if (!world.Objectives || world.ObjectiveCount > protocol::Mission::Limit)
                return {};
            return { world.Objectives.Get(), world.ObjectiveCount };
        }

        /// @param world Current mission.
        /// @param id Objective definition key.
        /// @return Objective for this action, if present.
        Objective* Find(const World& world, std::uint64_t id)
        {
            for (auto& row : Rows(world))
                if (row.Definition && row.Definition->ID() == id)
                    return &row;
            return nullptr;
        }
    }

    Objectives::Objectives(API& service, Events& channel) :
        network(service),
        events(channel)
    {
    }

    bool Objectives::Install(foundry::HookGroup& hooks)
    {
        if (!ObjectiveAction::Trigger || !Objective::Advance || !MissionScore::Current || !Pickup::Update || !PickupManager::Current || !PickupManager::Remove)
            return false;
        hooks.HookFunction(ObjectiveAction::Trigger, [this](auto& original, GPointer<ObjectiveAction> action, GPointer<void> instigator)
        {
            if (!action || !owner || !Collect(*action))
                original(action, instigator);
        });
        hooks.HookFunction(Pickup::Update, [this](auto& original, GPointer<Pickup> item, float seconds)
        {
            if (awaiting)
                return;
            const auto previous = pickup;
            if (owner && item && item->Active)
                pickup = item->Object.ID();
            original(item, seconds);
            pickup = previous;
        });
        return true;
    }

    bool Objectives::Collect(const ObjectiveAction& action)
    {
        const auto data = action.Data;
        const auto id = action.Object.ID();
        const auto* world = World::Get();
        if (!data || data->Mode != 1 || !id || !world)
            return false;
        const auto* row = Find(*world, data->ID());
        if (!row)
            return false;
        // BLACK increments the primary count before requesting completion. A guest's
        // script can fire either side of the host report, even during the results fade.
        if (network.GetRoom().Mode == Role::Guest)
        {
            const auto* game = Game::Get();
            if ((row->Definition->Flags & Terminal) || (game && (game->MissionState.Flags & 2)))
                return true;
        }
        if (!(row->Definition->Flags & Secondary))
            return false;
        if (network.GetRoom().Mode == Role::Guest || awaiting || state.Actions.contains(id))
            return true;
        if ((row->State != 1 && row->State != 2) || state.Actions.size() >= protocol::Mission::Limit)
            return false;
        state.Actions.insert(id);
        if (pickup)
            state.Pickups.insert(pickup);
        Event event(Operation::Objective);
        Write(event.Data, 10, id);
        Write(event.Data, 22, data->ID());
        Write(event.Data, 30, data->Message);
        Write(event.Data, 34, pickup);
        changes.push_back(event);
        foundry::Logger::Info("multiplayer: collected action {:x} pickup {:x}", id, pickup);
        return false;
    }

    void Objectives::CheckContacts(const Player& local)
    {
        const auto manager = *PickupManager::Current;
        if (!manager || !local.Playing || state.Actions.size() >= protocol::Mission::Limit)
            return;
        // The server owns the pickup, script key, message and advancement. A guest
        // contributes only its latest accepted feet and never dispatches a script.
        std::array<const Player*, Capacity> nearby = {};
        std::size_t players = 0;
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            const auto* peer = network.GetPlayer(slot);
            if (peer && Contact::Eligible(*peer, local, network.GetSampleAge(slot)))
                nearby[players++] = peer;
        }
        if (!players)
            return;
        for (std::size_t i = 0, count = PickupPool::GetCapacity(*manager); i < count; ++i)
        {
            auto* item = PickupPool::Find(*manager, i);
            if (!item || !item->Active || item->Removing || item->Kind != 3 || !item->Object.ID() || state.Pickups.contains(item->Object.ID()))
                continue;
            // USA 0x1EAF0E queues one removal even when two players touch the same
            // objective this frame. Pickup::Update dispatches its actions at 0x1E4678.
            for (std::size_t j = 0; j < players; ++j)
                if (Contact::Touches(nearby[j]->Feet, item->Position))
                {
                    PickupManager::Remove(manager, GPointer<Pickup>::Of(item), 1);
                    break;
                }
        }
    }

    void Objectives::Apply(const Event& event, World& world)
    {
        if (network.GetRoom().Mode != Role::Guest)
            return;
        auto* row = Find(world, Read<std::uint64_t>(event.Data, 22));
        const auto id = event.ID();
        if (!id || !row || !(row->Definition->Flags & Secondary) || (row->Definition->Flags & Terminal) ||
            state.Actions.size() >= protocol::Mission::Limit || !state.Actions.insert(id).second)
            return;
        const auto item = Read<std::uint64_t>(event.Data, 34);
        if (item)
            dirty |= state.Pickups.insert(item).second;
        if (row->State != 3)
        {
            if (!row->State)
                row->State = 1;
            Objective::Advance(GPointer<Objective>::Of(row), Read<std::uint32_t>(event.Data, 30));
        }
        foundry::Logger::Info("multiplayer: shared action {:x} pickup {:x}", id, item);
    }

    std::vector<std::uint8_t> Objectives::Capture(const World& world, const MissionStatistics& scores)
    {
        const auto rows = Rows(world);
        if (rows.size() != world.ObjectiveCount)
            return {};
        state.Scores = scores.Counts;
        state.Rows.clear();
        state.Rows.reserve(rows.size());
        for (const auto& row : rows)
        {
            if (!row.Definition)
                return {};
            state.Rows.push_back({ row.Definition->ID(), row.Progress, row.State });
        }
        return state.Encode();
    }

    bool Objectives::Restore(Bytes data, World& world, MissionStatistics& scores)
    {
        auto snapshot = protocol::Mission::Decode(data);
        const auto rows = Rows(world);
        if (!snapshot || snapshot->Rows.size() != world.ObjectiveCount || rows.size() != world.ObjectiveCount)
            return false;
        std::map<std::uint64_t, Objective*> index;
        for (auto& row : rows)
            if (!row.Definition || !index.emplace(row.Definition->ID(), &row).second)
                return false;
        for (const auto& row : snapshot->Rows)
            if (!index.contains(row.ID))
                return false;
        for (const auto& row : snapshot->Rows)
        {
            auto& destination = *index.at(row.ID);
            destination.Progress = row.Progress;
            destination.State = row.State;
        }
        state = std::move(*snapshot);
        scores.Counts = state.Scores;
        dirty = true;
        foundry::Logger::Info("multiplayer: restored {} objectives, {} actions, {} pickups", rows.size(), state.Actions.size(), state.Pickups.size());
        return true;
    }

    void Objectives::Finish(const protocol::MissionReport& report)
    {
        const auto score = *MissionScore::Current;
        if (!report.Valid() || !score || !score->Values)
            return;
        std::ranges::copy(report.Counts, score->Values->Counts.begin());
        const auto* world = World::Get();
        if (!world || !report.Counts[0])
            return;
        // Each campaign mission has one terminal row. Match the completed
        // snapshot without calling Advance and crediting the objective twice.
        for (auto& row : Rows(*world))
            if (row.Definition && (row.Definition->Flags & Terminal))
            {
                row.Progress = row.Definition->Target;
                row.State = 3;
                break;
            }
    }

    void Objectives::Hide()
    {
        const auto manager = *PickupManager::Current;
        if (!manager)
            return;
        dirty = false;
        for (std::size_t i = 0, count = PickupPool::GetCapacity(*manager); i < count; ++i)
        {
            auto* item = PickupPool::Find(*manager, i);
            if (item && item->Active && !item->Removing && state.Pickups.contains(item->Object.ID()))
                PickupManager::Remove(manager, GPointer<Pickup>::Of(item), 0);
        }
    }

    void Objectives::Prepare(Player& local)
    {
        const auto room = network.GetRoom();
        const auto session = network.GetParticipant(0);
        const auto* host = network.GetSample(0);
        const bool guest = room.Mode == Role::Guest && room.Local < Capacity;
        if (owner != session || local.Load != generation || (guest && host && host->Ready && host->Load != hostLoad))
        {
            state = {};
            changes.clear();
            recipients = {};
            owner = session;
            generation = local.Load;
            hostLoad = host ? host->Load : 0;
            unit = 0;
            awaiting = guest;
            dirty = false;
        }
        if (!guest || !local.Ready)
            awaiting = false;
        local.Joining = 0;
        if (guest && !local.Ready)
            local.Joining = 1;
        else if (awaiting)
            local.Joining = 2;
    }

    void Objectives::Replicate(std::uint8_t slot, const Player& local, const World& world, const MissionStatistics& scores, std::uint64_t now)
    {
        auto& target = recipients[slot];
        const auto participant = network.GetParticipant(slot);
        if (target.Participant != participant)
            target = {};
        const auto* peer = network.GetPlayer(slot);
        // Keep the cursor when only the UDP pose expires. The same occupant can
        // return to this attempt without requesting another baseline.
        if (!peer || !peer->Ready || peer->Level != local.Level || peer->Difficulty != local.Difficulty)
            return;
        if (target.Load != peer->Load)
            target = {};
        if (peer->Joining == 2)
        {
            if (now < target.Retry)
                return;
            const auto data = Capture(world, scores);
            if (data.empty() || !network.Send(slot, Stream::Mission, data))
            {
                target = { participant, peer->Load, now + 1000, 0 };
                foundry::Logger::Warn("multiplayer: cannot capture {} objective rows", world.ObjectiveCount);
                return;
            }
            target = { participant, peer->Load, now + 15000, changes.size() };
            foundry::Logger::Info("multiplayer: baseline for slot {} load {} with {} objectives, {} actions, {} pickups", slot, peer->Load, state.Rows.size(), state.Actions.size(), state.Pickups.size());
            return;
        }
        if (peer->Joining || !target.Participant)
            return;
        for (unsigned budget = 0; budget < 8 && target.Next < changes.size(); ++budget)
        {
            if (!events.SendTo(slot, changes[target.Next]))
                break;
            ++target.Next;
        }
    }

    bool Objectives::Update(const Player& local, World& world, std::uint64_t now)
    {
        const auto room = network.GetRoom();
        const auto score = *MissionScore::Current;
        if (!score || !score->Values || !owner)
            return false;
        if (room.Mode == Role::Host)
        {
            CheckContacts(local);
            for (std::uint8_t slot = 1; slot < Capacity; ++slot)
                Replicate(slot, local, world, *score->Values, now);
        }
        else if (awaiting)
        {
            const auto size = network.Receive(0, Stream::Mission, {});
            if (!size)
                return false;
            std::vector<std::uint8_t> data(size);
            if (network.Receive(0, Stream::Mission, data) != size || !Restore(data, world, *score->Values))
            {
                foundry::Logger::Warn("multiplayer: discarded incompatible mission snapshot");
                return false;
            }
            awaiting = false;
        }
        if ((dirty || unit != local.Unit) && !state.Pickups.empty())
            Hide();
        unit = local.Unit;
        return true;
    }
}
