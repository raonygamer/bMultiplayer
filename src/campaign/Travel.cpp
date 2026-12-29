#include <multiplayer/campaign/Travel.hpp>
#include <multiplayer/campaign/Volume.hpp>

#include <foundry/Logger.hpp>

#include <utility>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// @param position Native character position.
        /// @return Three world coordinates.
        Vector Feet(const std::array<float, 4>& position)
        {
            return { position[0], position[1], position[2] };
        }

        /// @param key Script key of a pending area or zero at first contact.
        /// @param address Register value at the advance call, or zero when recovering by key.
        /// @return A live advance volume. Other callers leave unrelated values in ESI.
        AreaTrigger* Boundary(std::uint64_t key, std::uint32_t address = 0)
        {
            const auto* objects = MissionObjects::Get();
            if (!objects || (!address && !key))
                return nullptr;
            for (std::size_t list = 0; list < objects->Triggers.size(); ++list)
            {
                const auto areas = objects->Triggers[list];
                for (unsigned index = 0; areas && index < objects->TriggerCounts[list]; ++index)
                {
                    const auto area = areas[index];
                    if (!area || (address && address != area.GetAddress()) || (key && key != area->Object.ID()))
                        continue;
                    if (area->Object.Methods.Get() == AreaTrigger::Methods.Get() && area->Operation == AreaTrigger::Action::Advance && !area->Mode)
                        return area.Get();
                }
            }
            return nullptr;
        }

        /// @param world Loaded mission.
        /// @return Next unit when resident and ready for activation.
        UnitSlot* Next(World& world)
        {
            if (!world.Definition || world.Unit >= world.Definition->UnitCount)
                return nullptr;
            auto& spare = world.Slots[1 - world.GetSlot()];
            if (spare.Resident != world.Unit + 1 || spare.State != UnitSlot::Ready || !spare.IsSettled())
                return nullptr;
            return &spare;
        }
    }

    Travel::Travel(API& service, const Actors& players) :
        history(service),
        network(service),
        actors(players)
    {
    }

    bool Travel::Install(foundry::HookGroup& hooks)
    {
        if (!MissionObjects::Current || !MissionObjects::Update || !AreaTrigger::Methods || !AreaTrigger::Unit ||
            !SceneAction::Type31 || !SceneAction::Type32 ||
            !World::ActivateNext || !World::Advance || !Game::ResumeStreaming || !history.Install(hooks))
            return false;
        hooks.HookFunction(MissionObjects::Update, [this](auto& original, GPointer<MissionObjects> objects, float seconds, GPointer<void> actor)
        {
            original(objects, seconds, actor);
            if (host && network.GetRoom().Members != 1 && objects && objects.Get() == MissionObjects::Get())
                if (auto* world = World::Get())
                    Walk(*objects, *world);
        });
        hooks.HookFunction(World::Advance, [this](auto& original, GPointer<World> world, int unit)
        {
            if (host && !advancing && world && Hold(*world, unit, original.GetFrame().GetRegister(bjit::guest::Register::ESI)))
                return;
            original(world, unit);
        });
        hooks.HookFunction(World::ActivateNext, [this](auto& original, GPointer<World> world, int current)
        {
            // A server placement may land directly on the next activation
            // trigger without crossing the advance box on this machine. Keep
            // both resident buffers until the server allows the earlier gate.
            if (host && world && !pending.Target && !world->Transition && world->Unit + 1 == current &&
                network.GetRoom().Mode == Role::Guest && Waiting(*world))
            {
                if (const auto* spare = Next(*world); spare && spare->Active)
                    pending = { 0, current, 0 };
            }
            if (world && pending.Target == current && world->Unit + 1 == current)
            {
                // The player reached the next door with both buffers still in use.
                auto* game = Game::Get();
                if (game && !game->Stalled && !game->StallRequest)
                {
                    stalled = true;
                    game->StallRequest = 1;
                }
                return false;
            }
            return original(world, current);
        });
        return true;
    }

    Travel::Crossing Travel::Reached(std::uint8_t slot) const noexcept
    {
        const auto* player = network.GetPlayer(slot);
        if (!player || !player->Ready || player->Down || player->Joining)
            return {};
        if (!slot)
            return pending;
        const auto& walker = walkers[slot];
        if (walker.Participant != network.GetParticipant(slot) || walker.Load != player->Load)
            return {};
        const auto* path = network.GetPath(slot);
        if (!path || !Volume::Continues(*path, walker.Next))
            return {};
        return walker.Reached;
    }

    void Travel::Arrived(std::uint8_t slot, std::uint8_t leader) noexcept
    {
        if (slot >= Capacity || leader >= Capacity)
            return;
        arrivals[slot] = {};
        const auto* player = network.GetPlayer(slot);
        const auto* other = network.GetPlayer(leader);
        const auto crossing = Reached(leader);
        if (!player || !other || slot == leader || !crossing.Key || crossing.Target != player->Unit + 1 ||
            (slot && !Volume::Together(*other, *player)))
            return;
        // The host's next sample will contain the landing. Check proximity
        // against that sample before counting it, never the pre-regroup pose.
        arrivals[slot] = { network.GetParticipant(slot), network.GetPlacement(slot),
                           network.GetParticipant(leader), network.GetPlacement(leader), leader, crossing };
    }

    Travel::Crossing Travel::Enter(std::uint8_t slot, Crossing gate) noexcept
    {
        // Placement resets the native previous position. A player landing in
        // the doorway still has to back out on the original approach side.
        const auto arrival = std::exchange(arrivals[slot], {});
        if (arrival.Gate.Key == gate.Key && arrival.Gate.Target == gate.Target && arrival.Gate.Direction &&
            arrival.Member == network.GetParticipant(slot) && arrival.Placement == network.GetPlacement(slot))
            gate.Direction = arrival.Gate.Direction;
        return gate;
    }

    bool Travel::Accompanied(std::uint8_t slot, const Player& peer) const noexcept
    {
        const auto& proof = arrivals[slot];
        if (!proof.Gate.Key || network.GetParticipant(slot) != proof.Member || network.GetPlacement(slot) != proof.Placement ||
            network.GetParticipant(proof.Seat) != proof.Leader || network.GetPlacement(proof.Seat) != proof.LeaderPlacement)
            return false;
        const auto crossing = Reached(proof.Seat);
        const auto* other = network.GetPlayer(proof.Seat);
        return other && crossing.Target == peer.Unit + 1 && crossing.Key == proof.Gate.Key && Volume::Together(*other, peer);
    }

    bool Travel::AtGate(std::uint8_t slot, const Player& peer) const noexcept
    {
        return slot && slot < Capacity && (Reached(slot).Target == peer.Unit + 1 || Accompanied(slot, peer));
    }

    bool Travel::CanSeparate(std::uint8_t slot, const Player& peer, std::uint8_t other) const noexcept
    {
        if (!AtGate(slot, peer))
            return true;
        // Deploy clears the path that proved this player reached the door.
        // Wait for the other body's own sweep before using it as the witness.
        // Assisted arrivals cannot vouch for each other.
        const auto crossing = Reached(other);
        return crossing.Key && crossing.Target == peer.Unit + 1;
    }

    void Travel::Confirm(std::uint8_t unit) noexcept
    {
        confirmed = unit;
    }

    bool Travel::Waiting(const World& world) const
    {
        const auto room = network.GetRoom();
        if (room.Mode == Role::Guest)
        {
            // Route zero owns the streaming decision even when its player is down.
            const auto* server = network.GetSample(0);
            return room.Local == Unassigned || !server || !server->Ready || server->Level != world.Level || server->Unit <= world.Unit;
        }
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            if (!(room.Members & (1 << slot)))
                continue;
            const auto* peer = network.GetSample(slot);
            if (!peer || !peer->Ready || peer->Level != world.Level)
                return true;
            if (peer->Down)
                continue;
            if (peer->Joining || peer->Unit != world.Unit)
                return true;
            // The body stays at the door while a connection stalls. Preserve
            // that fact in corrections, but keep both buffers until contact resumes.
            if (network.GetSampleAge(slot) > 250 || !AtGate(slot, *peer))
                return true;
        }
        return false;
    }

    bool Travel::Hold(World& world, int unit, std::uint32_t caller)
    {
        if (!world.Definition || unit != world.Unit + 1 || unit > world.Definition->UnitCount || !Waiting(world))
            return false;
        auto* area = Boundary(0, caller);
        if (!area)
            return false;
        const Volume box(area->Inverse, area->Half);
        pending = Enter(0, { area->Object.ID(), unit, box.Direction(Feet(world.Local.PreviousPosition), Feet(world.Local.Position)) });
        foundry::Logger::Info("multiplayer: waiting for the squad at unit {}", unit);
        return true;
    }

    void Travel::Release(World* world, bool rearm)
    {
        if (rearm && world)
            if (auto* area = Boundary(pending.Key))
                area->Armed = 1;
        pending = {};
        if (!stalled)
            return;
        stalled = false;
        auto* game = Game::Get();
        if (!game || !game->IsInMission())
            return;
        if (game->Stalled)
            Game::ResumeStreaming();
        else if (game->StallRequest == 1)
            game->StallRequest = 0;
    }

    void Travel::Advance(World& world)
    {
        Release(&world, false);
        arrivals = {};
        advancing = true;
        World::Advance(GPointer<World>::Of(&world), world.Unit + 1);
        advancing = false;
    }

    void Travel::Prepare(Player& local)
    {
        // A reconnect to the same host keeps the current mission and its doorway.
        const auto participant = network.GetParticipant(0);
        const auto id = !participant && network.GetRoom().Mode == Role::Guest ? host : participant;
        if (id != host || local.Load != load || (!local.Ready && pending.Target))
        {
            if (pending.Target)
            {
                auto* world = local.Ready && local.Load == load ? World::Get() : nullptr;
                auto* spare = world && world->LoadState == UnitSlot::Ready ? Next(*world) : nullptr;
                if (!id && spare && spare->Active && !world->Transition && pending.Target == world->Unit + 1)
                    Advance(*world);
                else
                    Release(world, spare != nullptr);
            }
            host = id;
            load = local.Load;
            confirmed = 0;
            walkers = {};
            arrivals = {};
            history.Reset();
        }
        if (!local.Ready || local.Down || local.Joining || confirmed != local.Unit + 1)
            confirmed = 0;
        if (!local.Ready)
            return;
        // The native guest trigger holds the buffers. Only the server knows
        // whether a safe landing beside a teammate also counted as a crossing.
        if (network.GetRoom().Mode == Role::Guest)
        {
            local.Waiting = confirmed;
            return;
        }
        const auto* world = World::Get();
        if (world && world->Unit == local.Unit)
            local.Waiting = pending.Target || Accompanied(0, local) || world->Transition == 1 || world->Transition == 3 ? local.Unit + 1 : 0;
    }

    void Travel::Placed(World& world, const Player* helper)
    {
        if (pending.Target)
            Release(&world, true);
        arrivals[0] = {};
        if (!helper || helper->Waiting != world.Unit + 1 || !helper->NextActive || !Next(world))
            return;
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
            if (network.GetPlayer(slot) == helper)
            {
                Arrived(0, slot);
                return;
            }
    }

    void Travel::Update(const Player& local)
    {
        auto* game = Game::Get();
        auto* world = local.Ready && game && game->IsInMission() && !game->Next ? World::Get() : nullptr;
        if (!world || world->LoadState != UnitSlot::Ready || !world->Definition || (game->MissionState.Flags & 3) ||
            game->MissionState.Phase.Get() == &game->Failed || game->MissionState.Phase.Get() == &game->Ending)
        {
            if (pending.Target)
                Release(nullptr, false);
            return;
        }
        if (pending.Target && (pending.Target != world->Unit + 1 || local.Down))
            Release(world, true);
        if (world->Transition || local.Unit != world->Unit || local.Joining)
            return;
        if (pending.Key)
        {
            auto* area = Boundary(pending.Key);
            if (!area || Volume(area->Inverse, area->Half).Returned(Feet(world->Local.Position), pending.Direction))
                Release(world, true);
        }
        const auto room = network.GetRoom();
        bool escort = false;
        bool activate = false;
        bool follow = false;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto* peer = network.GetSample(slot);
            if (!peer || slot == room.Local || !peer->Ready || peer->Level != local.Level || peer->Joining)
                continue;
            if (room.Mode == Role::Host && (local.Down || room.IsDedicatedServer()) && !peer->Down && peer->Unit == local.Unit)
                escort = true;
            if (peer->Unit == local.Unit)
            {
                if (room.Mode == Role::Host)
                {
                    const auto& walker = walkers[slot];
                    if (walker.Participant == network.GetParticipant(slot) && walker.Load == peer->Load && walker.Activate == local.Unit)
                        activate = true;
                }
                else if (!slot && peer->NextActive)
                    activate = true;
            }
            if (slot == 0 && peer->Unit > local.Unit && peer->Unit <= world->Definition->UnitCount)
                follow = true;
        }
        // A dedicated simulation and a downed host both follow the living squad.
        if (escort && !Waiting(*world))
            follow = true;
        auto* next = Next(*world);
        if (next && !next->Active && (activate || follow || pending.Target))
        {
            World::ActivateNext(GPointer<World>::Of(world), world->Unit);
            return;
        }
        if (!pending.Target && !follow && !Accompanied(0, local))
            return;
        if (!next || !next->Active || (!follow && Waiting(*world)))
            return;
        Advance(*world);
    }
}
