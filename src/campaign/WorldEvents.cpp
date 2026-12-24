#include <multiplayer/campaign/WorldEvents.hpp>
#include <multiplayer/protocol/Packet.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/black/Weapon.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;
    using protocol::Read;
    using protocol::Write;

    namespace
    {
        /// @param requested Hit sound class sent by the host.
        /// @return A noise mapped to a loaded weapon, or zero before the armoury is ready.
        unsigned SelectNoise(unsigned requested)
        {
            const auto* database = WeaponDatabase::Get();
            const auto usable = [database](unsigned id)
            {
                if (id == 0 || id > 18 || !database)
                    return false;
                const auto type = WeaponDatabase::NoiseWeapons[id];
                return type >= 0 && database->Definition(type);
            };
            if (usable(requested))
                return requested;
            const auto types = *WeaponDatabase::NoiseClasses;
            const auto fallback = types ? types[0] : 0;
            return usable(fallback) ? fallback : 0;
        }
    }

    WorldEvents::WorldEvents(API& service, Actors& characters) :
        network(service),
        actors(characters),
        events(service),
        life(service),
        outcome(service, events, life),
        objectives(service, events)
    {
    }

    bool WorldEvents::Install(foundry::HookGroup& hooks)
    {
        if (!Character::Die || !Character::DeathManager || !WeaponDatabase::Current || !WeaponDatabase::NoiseWeapons || !WeaponDatabase::NoiseClasses || !MissionScore::RecordKill ||
            !objectives.Install(hooks) || !life.Install(hooks) || !outcome.Install(hooks))
            return false;
        hooks.HookFunction(Character::Die, [this](auto& original, std::uint32_t noise, GPointer<void> manager, GPointer<Character> victim, std::uint32_t part, GPointer<const Vector4> direction, float damage, GPointer<Character> shooter)
        {
            if (!applying && victim && victim->Brain && victim->Type != Character::Player && victim->Object.Key != Identity{})
            {
                const auto room = network.GetRoom();
                if (room.Mode == Role::Host && room.Members != 1 && !Actors::IsPartner(victim->Object.Key))
                    Send(shooter.Get(), victim->Object.Key, noise, part, direction ? *direction : Vector4{ 0, 0, 1, 0 }, damage);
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

    void WorldEvents::Send(Character* shooter, Identity key, unsigned noise, unsigned part, const Vector4& direction, float damage)
    {
        const auto* host = network.GetPlayer(0);
        if (!host || !host->Ready)
            return;
        Event event(Operation::Death);
        event.Data[7] = static_cast<std::uint8_t>(part);
        auto* world = World::Get();
        event.Data[9] = world && shooter == &world->Local ? 0 : Unassigned;
        for (std::uint8_t slot = 1; shooter && slot < Capacity; ++slot)
            if (actors.Partner(slot) == shooter)
                event.Data[9] = slot;
        Write(event.Data, 10, key);
        event.Data[20] = 1;
        event.Data[21] = static_cast<std::uint8_t>(noise);
        Write(event.Data, 22, direction);
        Write(event.Data, 38, damage);
        events.Post(event);
        foundry::Logger::Info("multiplayer: kill {:x} {:x} part {} noise {}", key[0], key[1], part, noise);
    }

    void WorldEvents::Apply(Bytes record, World& world)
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
        auto length = std::hypot(vector[0], vector[1], vector[2]);
        if (length > .01f)
            *ray = { vector[0] / length, vector[1] / length, vector[2] / length, 0 };
        else
            *ray = { 0, 0, 1, 0 };
        const auto damage = Read<float>(record, 38);
        if (!std::isfinite(damage))
            return;
        const auto power = std::clamp(damage, 1.f, 10000.f);
        const auto noise = SelectNoise((record[20] & 1) ? record[21] : 0);
        if (!noise)
            return;
        const auto part = record[7] < 16 ? record[7] : 0;
        applying = true;
        body->Health = 0;
        const bool credited = (record[20] & 2) != 0;
        if (auto score = *MissionScore::Current; credited && score && score->Values)
        {
            MissionScore::RecordKill(score);
            score->KillFlags = 0;
        }
        auto* shooter = credited ? &world.Local : actors.Partner(record[9]);
        // The native routine measures the attacker's distance unconditionally
        // (0x205DA3). Environmental deaths and departed peers have no local actor.
        Character::Die(noise, *Character::DeathManager, GPointer<Character>::Of(body), part, ray, power, GPointer<Character>::Of(shooter ? shooter : &world.Local));
        applying = false;
        foundry::Logger::Info("multiplayer: applied death {:x} {:x}", key[0], key[1]);
    }

    void WorldEvents::Prepare(Player& local)
    {
        objectives.Prepare(local);
    }

    void WorldEvents::Update(const Player& local, std::uint64_t now)
    {
        life.Update(local, now);
        auto* world = local.Ready ? World::Get() : nullptr;
        auto* game = Game::Get();
        if (!world || !game || game->Next || !game->IsInMission() || world->Transition || world->LoadState != UnitSlot::Ready)
            return;
        const auto room = network.GetRoom();
        outcome.Update(local, *game);
        if (game->Next || room.Local >= Capacity || !objectives.Update(local, *world, now))
            return;
        for (std::uint8_t source = 0; source < Capacity; ++source)
        {
            Event event;
            for (unsigned i = 0; i < 16 && events.Take(source, local, event); ++i)
            {
                switch (event.Type())
                {
                case Operation::Death:
                    Apply(event.Data, *world);
                    break;
                case Operation::Flow:
                    outcome.Apply(event);
                    break;
                case Operation::Objective:
                    if (objectives.Apply(event, *world) && room.Mode == Role::Host)
                        events.Post(event, true);
                    break;
                default:
                    break;
                }
            }
        }
    }
}
