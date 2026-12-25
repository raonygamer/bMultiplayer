#include <algorithm>
#include <bit>
#include <bjit/hook/Manager.hpp>
#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>
#include <multiplayer/campaign/Combat.hpp>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// Bullet::Step calls WorldHit::Trace after pushing the world, mask 0x54, no ignored body,
        /// 1 and the result in reverse order. The character intersection skips that body at 0x1CDDFD.
        constinit const foundry::game::CodeSite CharacterRay = { { 0x001E2779 }, "E8 72 88 FF FF 84 C0 74 0D 8D 44 24 30 8B CE E8" };
    }

    Combat::Combat(API& service, Actors& characters) :
        network(service),
        actors(characters)
    {
    }

    bool Combat::Install(foundry::HookGroup& hooks)
    {
        if (!BulletPool::Update || !BulletPool::Spawn || !Bullet::Step || !FireMode::Fire || !WeaponDatabase::Current || !Character::TakeDamage)
            return false;
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "partner bullet trace", { &CharacterRay, 1 }))
            return false;
        // A local bullet naturally passes through its owner. Only replace the empty exclusion on
        // the replayed bullet's character test. Other rays, including sight and cover, stay native.
        hooks.HookInstruction(CharacterRay.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (source == Unassigned)
                return;
            if (auto* partner = actors.Partner(source))
            {
                constexpr std::uint32_t IgnoreArgument = 8;
                auto ignored = GPointer<GPointer<Character>>(cpu.GetRegister(bjit::guest::Register::ESP) + IgnoreArgument);
                if (!*ignored)
                    *ignored = GPointer<Character>::Of(partner);
            }
        });
        hooks.HookFunction(BulletPool::Update, [this](auto& original, GPointer<BulletPool> pool)
        {
            if (enabled)
                Advance();
            original(pool);
        });
        hooks.HookFunction(FireMode::Fire, [this](auto& original, GPointer<FireMode> gun)
        {
            auto* world = enabled ? World::Get() : nullptr;
            const auto weapon = gun ? gun->Weapon : nullptr;
            if (world && weapon && weapon->Owner && weapon->Owner.Get() != &world->Local && source == Unassigned && gun->Data)
                actors.Discharge(*weapon->Owner, world->Timer.Time, gun->Data->ShotInterval);
            if (!world || !weapon || !weapon->Definition || weapon->Owner.Get() != &world->Local || source != Unassigned || capturing)
                return original(gun);
            pending.Time = clock;
            pending.Count = 0;
            pending.Level = world->Level;
            pending.Type = weapon->ID;
            pending.Name = std::bit_cast<Identity>(weapon->Definition->Name);
            pending.Flags = (weapon->Suppressed ? 1 : 0) | (weapon->ScopeReady ? 2 : 0);
            capturing = true;
            original(gun);
            capturing = false;
            if (pending.Count)
                Send();
        });
        hooks.HookFunction(BulletPool::Spawn, [this](auto& original, GPointer<const Vector4> point, GPointer<BulletPool> pool, GPointer<FireMode> gun, GPointer<const Vector4> direction, float range, float speed, std::uint32_t flags)
        {
            if (!capturing || !point || !direction || pending.Count >= pending.Pellets.size())
                return original(point, pool, gun, direction, range, speed, flags);
            const Pellet pellet{ *point, *direction };
            if (!original(point, pool, gun, direction, range, speed, flags))
                return false;
            pending.Pellets[pending.Count++] = pellet;
            pending.Range = range;
            pending.Speed = speed;
            pending.Mode = static_cast<std::uint8_t>(flags);
            return true;
        });
        hooks.HookFunction(Character::TakeDamage, [this](auto& original, GPointer<Character> target, std::uint32_t first, std::uint32_t second, float power, std::uint32_t fourth, std::uint32_t fifth, GPointer<Character> shooter, std::uint32_t last)
        {
            if (enabled && target)
            {
                if (actors.IsRemote(*target))
                {
                    if (!IsPartner(target->Object.Key))
                        target->Hit = 1;
                    return 0u;
                }
                if (source != Unassigned)
                {
                    if (target->Type == Character::Player)
                        return 0u;
                    if (auto* body = actors.Partner(source))
                        shooter = GPointer<Character>::Of(body);
                }
            }
            return original(target, first, second, power, fourth, fifth, shooter, last);
        });
        return true;
    }

    void Combat::Send()
    {
        const auto room = network.GetRoom();
        pending.Load = load;
        pending.Revision = 1;
        for (std::uint8_t i = 0; i < Capacity; ++i)
        {
            const auto* peer = network.GetPlayer(i);
            if (i == room.Local || !peer || !peer->Ready || peer->Level != pending.Level)
                continue;
            pending.Target = peer->Load;
            const auto size = offsetof(Shot, Pellets) + pending.Count * sizeof(Pellet);
            network.Send(i, Stream::Shots, { reinterpret_cast<const std::uint8_t*>(&pending), size });
        }
    }

    void Combat::Fire(std::uint8_t slot, const Shot& shot, World& world)
    {
        auto* database = WeaponDatabase::Get();
        const auto* entry = database ? database->Definition(shot.Type) : nullptr;
        if (!entry || !entry->Optics || entry->Name != std::bit_cast<std::uint64_t>(shot.Name) || shot.Count > std::max(1, entry->Optics->Player.Pellets))
            return;
        auto& block = shooters[slot].Block;
        if (!block)
        {
            const auto raw = foundry::GAllocator::Allocate(sizeof(Replay) + 15);
            if (!raw)
                return;
            block = GPointer<Replay>((raw.GetAddress() + 15) & ~15u);
            *block = {};
        }
        block->Origin = shot.Pellets.front().Origin;
        block->Origin[3] = 1;
        Announce(slot, shot, *entry, *block);
        for (unsigned i = 0; i < shot.Count; ++i)
        {
            auto& bullets = block->Pool.Shots;
            const auto free = std::ranges::find(bullets, 0, &Bullet::Live);
            if (free == bullets.end())
                break;
            auto& origin = block->Sources[free - bullets.begin()];
            auto& weapon = origin.Weapon;
            auto& gun = origin.Fire;
            weapon.ID = shot.Type;
            weapon.Definition = GPointer<const WeaponDefinition>::Of(entry);
            weapon.Optics = entry->Optics.As<WeaponOptics>();
            weapon.Owner = GPointer<Character>::Of(&world.Local);
            weapon.InventoryOwner = GPointer<Inventory>::Of(&world.Local.Carried);
            weapon.Primary = GPointer<FireMode>::Of(&gun);
            weapon.SpreadScale = 1;
            weapon.Suppressed = shot.Flags & 1;
            weapon.ScopeReady = (shot.Flags >> 1) & 1;
            gun.Weapon = GPointer<WeaponInstance>::Of(&weapon);
            gun.Settings = entry->Optics;
            gun.Data = GPointer<const FireModeData>::Of(&entry->Optics->Player);
            gun.Type = entry->Optics->FireType;
            gun.Reserve = entry->Optics->Burst;
            gun.Rounds = static_cast<std::uint16_t>(entry->Optics->MagazineSize);
            block->Origin = shot.Pellets[i].Origin;
            block->Origin[3] = 1;
            block->Direction = shot.Pellets[i].Direction;
            block->Direction[3] = 0;
            if (BulletPool::Spawn(GPointer<Vector4>::Of(&block->Origin), GPointer<BulletPool>::Of(&block->Pool), weapon.Primary, GPointer<Vector4>::Of(&block->Direction), std::min(shot.Range, entry->Optics->Player.Range), shot.Speed, shot.Mode))
                Trace(*block, free->Reach);
        }
        foundry::Logger::Debug("multiplayer: replay from {} weapon {} pellets {}", slot, shot.Type, shot.Count);
    }

    void Combat::Step(std::uint8_t slot, World& world)
    {
        auto block = shooters[slot].Block;
        if (!block || world.Timer.Delta <= 0)
            return;
        for (auto& bullet : block->Pool.Shots)
            if (bullet.Live)
                Bullet::Step(GPointer<Bullet>::Of(&bullet), world.Timer.Delta);
    }

    void Combat::Update(const Player& sample, std::uint64_t now)
    {
        clock = static_cast<std::uint32_t>(now);
        const auto room = network.GetRoom();
        auto* game = Game::Get();
        auto* world = sample.Ready && game && game->IsInMission() && !game->Next ? World::Get() : nullptr;
        const bool play = world && world->LoadState == UnitSlot::Ready && room.Local < Capacity && std::popcount(room.Members) > 1;
        if (enabled && (!play || load != sample.Load))
            for (auto& shooter : shooters)
                shooter.Reset();
        enabled = play;
        load = sample.Load;
    }

    void Combat::Shooter::Reset()
    {
        if (!Participant)
            return;
        Participant = 0;
        Voice = {};
        if (Block)
            Block->Pool.Shots = {};
    }

    void Combat::Advance()
    {
        const auto room = network.GetRoom();
        const auto* local = network.GetPlayer(room.Local);
        const auto* game = Game::Get();
        if (!local || !local->Ready || !game || !game->IsInMission() || game->Next || game->Paused || game->Stalled)
            return;
        auto* world = World::Get();
        if (!world || world->LoadState != UnitSlot::Ready || world->Transition || world->Level != local->Level || world->Timer.Delta <= 0)
            return;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            if (slot == room.Local)
                continue;
            auto& shooter = shooters[slot];
            const auto* player = network.GetPlayer(slot);
            if (!player || !player->Ready || player->Level != local->Level)
            {
                shooter.Reset();
                continue;
            }
            const auto id = network.GetParticipant(slot);
            if (shooter.Participant != id || shooter.Load != player->Load)
            {
                shooter.Reset();
                shooter.Participant = id;
                shooter.Load = player->Load;
            }
            source = slot;
            Shot shot;
            for (unsigned i = 0; i < 8; ++i)
            {
                const auto bytes = network.Receive(slot, Stream::Shots, { reinterpret_cast<std::uint8_t*>(&shot), sizeof(shot) });
                if (!bytes || bytes > sizeof(shot))
                    break;
                if (shot.Matches(bytes, *player, *local))
                    Fire(slot, shot, *world);
            }
            Step(slot, *world);
            source = Unassigned;
        }
    }
}
