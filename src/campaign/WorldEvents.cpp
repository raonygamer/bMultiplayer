#include <multiplayer/campaign/WorldEvents.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;
    using protocol::Read;
    using protocol::Write;

    WorldEvents::WorldEvents(API& service, Actors& characters) :
        network(service),
        actors(characters)
    {
    }

    bool WorldEvents::Install(foundry::HookGroup& hooks)
    {
        if (!Character::Die || !Character::DeathManager)
            return false;
        hooks.HookFunction(Character::Die, [this](auto& original, std::uint32_t noise, GPointer<void> manager, GPointer<Character> victim, std::uint32_t part, GPointer<const Vector4> direction, float damage, GPointer<Character> shooter)
        {
            if (!applying && victim && victim->Brain && victim->Type != Character::Player && victim->Object.Key != Identity{})
            {
                const auto room = network.GetRoom();
                if (room.Mode == Role::Host && room.Members != 1 && !Actors::IsPartner(victim->Object.Key))
                    Send(victim->Object.Key, noise, part, direction ? *direction : Vector4{ 0, 0, 1, 0 }, damage);
                else if (actors.IsFollowing() && !Actors::IsPartner(victim->Object.Key))
                {
                    victim->Health = std::max(1.f, victim->Health);
                    return;
                }
            }
            original(noise, manager, victim, part, direction, damage, shooter);
        });
        return true;
    }

    void WorldEvents::Send(Identity key, unsigned noise, unsigned part, const Vector4& direction, float damage)
    {
        const auto* host = network.GetPlayer(0);
        if (!host || !host->Ready)
            return;
        Record event{};
        event[4] = 1;
        event[5] = host->Level;
        event[6] = host->Load;
        event[7] = static_cast<std::uint8_t>(part);
        Write(event, 10, key);
        event[20] = 1;
        event[21] = static_cast<std::uint8_t>(noise);
        Write(event, 22, direction);
        Write(event, 38, damage);
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            const auto* peer = network.GetPlayer(slot);
            if (!peer || !peer->Ready || peer->Level != host->Level)
                continue;
            event[8] = slot;
            if (!network.Send(slot, Stream::World, event))
                foundry::Logger::Warn("multiplayer: death queue full for {}", slot);
        }
        foundry::Logger::Info("multiplayer: kill {:x} {:x} part {} noise {}", key[0], key[1], part, noise);
    }

    void WorldEvents::Apply(const Record& record, World& world)
    {
        const auto key = Read<Identity>(record, 10);
        if (Actors::IsPartner(key) || !*Character::DeathManager)
            return;
        actors.Retire(key);
        auto* body = Actors::Find(key);
        if (!body || body->LifeState != Character::Alive)
            return;
        const auto vector = Read<Vector4>(record, 22);
        if (!std::ranges::all_of(vector, [](float v)
        {
            return std::abs(v) < 4096.f;
        }))
            return;
        if (!ray)
        {
            const auto block = foundry::GAllocator::Allocate(31);
            if (!block)
                return;
            ray = GPointer<Vector4>((block.GetAddress() + 15) & ~15u);
        }
        *ray = vector;
        const auto damage = Read<float>(record, 38);
        if (!std::isfinite(damage))
            return;
        const auto power = std::clamp(damage, 1.f, 10000.f);
        const auto noise = record[21] < 12 ? record[21] : 0;
        const auto part = record[7] < 16 ? record[7] : 0;
        applying = true;
        body->Health = 0;
        Character::Die(noise, *Character::DeathManager, GPointer<Character>::Of(body), part, ray, power, GPointer<Character>::Of(&world.Local));
        applying = false;
        foundry::Logger::Info("multiplayer: applied death {:x} {:x}", key[0], key[1]);
    }

    void WorldEvents::Update(const Player& local)
    {
        auto* world = local.Ready ? World::Get() : nullptr;
        auto* game = Game::Get();
        if (!world || !game || game->Next || !game->IsInMission() || world->Transition || world->LoadState != UnitSlot::Ready)
            return;
        const auto room = network.GetRoom();
        if (room.Mode != Role::Guest || room.Local >= Capacity)
            return;
        const auto* host = network.GetPlayer(0);
        if (!host || !host->Ready || host->Level != world->Level)
            return;
        std::array<std::uint8_t, 134> buffer;
        for (unsigned i = 0; i < 16; ++i)
        {
            const auto length = network.Receive(0, Stream::World, buffer);
            if (!length)
                break;
            if (length != sizeof(Record) || buffer[4] != 1 || buffer[5] != local.Level || buffer[6] != host->Load)
                continue;
            Apply(Read<Record>(buffer, 0), *world);
        }
    }
}
