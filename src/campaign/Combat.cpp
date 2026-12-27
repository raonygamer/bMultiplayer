#include <algorithm>
#include <bit>
#include <bjit/hook/Manager.hpp>
#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>
#include <multiplayer/campaign/Combat.hpp>
#include <multiplayer/protocol/Control.hpp>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        using bjit::guest::Register;
        using foundry::game::CodeSite;

        /// Primary, secondary and held fire each refuse an allied target before a bullet exists.
        constexpr std::array<CodeSite, 3> TriggerChecks = { { { { 0x001EF3F7 }, "85 C0 74 12 39 90 C4 00 00 00 75 0A 8B B0 9C 03 00 00" },
                                                              { { 0x001EF432 }, "85 C0 74 12 39 90 C4 00 00 00 75 0A 8B 90 9C 03 00 00" },
                                                              { { 0x001EF628 }, "85 C0 74 21 39 98 C4 00 00 00 75 19 8B 88 9C 03 00 00" } } };

        /// Bullet hits on living characters normally compare their teams before computing damage.
        constexpr CodeSite CheckTeam = { { 0x001D8A46 }, "84 DB 75 27 8B 57 04 8B 82 F0 00 00 00 8B 90 84 03 00 00" };
        /// Evaluate range and falloff using the firing player's weapon.
        constexpr CodeSite Falloff = { { 0x001D8A71 }, "84 DB 8B 47 0C F3 0F 10 44 24 14 F3 0F 10 15" };
        /// The player handler has checked life state and invulnerability and loaded the shooter in ESI.
        constexpr CodeSite CheckBurst = { { 0x001ED9CC }, "8B 86 78 03 00 00 83 F8 FF 74 12 6A 01 50 A1" };
        /// Past the AI-only blank burst gate, before pain feedback and the health subtraction.
        constexpr CodeSite ApplyHit = { { 0x001EDA02 }, "8D 86 A0 00 00 00 8B 08 8B 50 04 89 4C 24 20" };

        /// Bullet::Step calls WorldHit::Trace after pushing the world, mask 0x54, no ignored body,
        /// 1 and the result in reverse order. The character intersection skips that body at 0x1CDDFD.
        constinit const foundry::game::CodeSite CharacterRay = { { 0x001E2779 }, "E8 72 88 FF FF 84 C0 74 0D 8D 44 24 30 8B CE E8" };
    }

    Combat::Combat(API& service, Actors& characters, Armory& supplies) :
        network(service),
        actors(characters),
        armory(supplies),
        spread(std::random_device{}())
    {
    }

    bool Combat::Install(foundry::HookGroup& hooks)
    {
        if (!BulletPool::Update || !BulletPool::Spawn || !Bullet::Step || !FireMode::Fire || !WeaponDatabase::Current)
            return false;
        const std::array sites = { CharacterRay, CheckTeam, Falloff, CheckBurst, ApplyHit };
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "partner bullet trace", sites))
            return false;
        if (!foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "squad trigger safety", TriggerChecks))
            return false;
        for (const auto& check : TriggerChecks)
            hooks.HookInstruction(check.Address, [this](bjit::hook::InstructionContext& cpu)
            {
                if (!actors.FriendlyFire())
                    return;
                // Clear this test's scratch copy only. Retain the green reticle,
                // the native aim point and actual affiliation for everyone else.
                auto& target = cpu.GetRegister(Register::EAX);
                const GPointer<const Character> body(target);
                if (body && body->Type == 1 && IsPartner(body->Object.Key))
                    target = 0;
            });
        // Keep the remote shooter's body out of its own ray. Include the native
        // host player in friendly-fire traces without changing the cover mask.
        hooks.HookInstruction(CharacterRay.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (source == Unassigned)
                return;
            if (auto* partner = actors.Partner(source))
            {
                constexpr std::uint32_t IgnoreArgument = 8;
                const auto stack = cpu.GetRegister(Register::ESP);
                auto ignored = GPointer<GPointer<Character>>(stack + IgnoreArgument);
                // On an unattended server the local body follows the first guest.
                // Including it in the ray absorbs shots before they reach the actual victim.
                if (actors.FriendlyFire() && !network.GetRoom().IsDedicatedServer())
                {
                    constexpr unsigned PlayerMask = 8; // Player intersection at 0x1CDED0.
                    *GPointer<std::uint32_t>(stack + 4) |= PlayerMask;
                }
                if (!*ignored)
                    *ignored = GPointer<Character>::Of(partner);
            }
        });
        hooks.HookInstruction(CheckTeam.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (!enabled || !actors.FriendlyFire())
                return;
            const auto target = GPointer<Character>(cpu.GetRegister(Register::ECX));
            if (!target)
                return;
            if (source != Unassigned && target->Type == Character::Player)
                cpu.ContinueAt(Falloff.Address);
            else if (network.GetRoom().Mode == Role::Host && IsPartner(target->Object.Key))
                cpu.ContinueAt(Falloff.Address);
        });
        hooks.HookInstruction(CheckBurst.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (source == Unassigned || !actors.FriendlyFire())
                return;
            if (auto* partner = actors.Partner(source))
            {
                // Friendly fire bypasses the native squad exclusion only for the current bullet.
                auto hit = GPointer<BulletHit>(cpu.GetRegister(Register::EBP) + 8);
                hit->Shooter = GPointer<Character>::Of(partner);
                cpu.GetRegister(Register::ESI) = hit->Shooter.GetAddress();
                cpu.ContinueAt(ApplyHit.Address);
            }
        });
        hooks.HookInstruction(ApplyHit.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            const auto hit = GPointer<BulletHit>(cpu.GetRegister(Register::EBP) + 8);
            if (actors.IsFollowing() && (source != Unassigned || (hit->Shooter && Actors::IsEnemy(*hit->Shooter))))
            {
                // Retain the native reaction. The server delivers the health change once.
                hit->Damage = 0;
                return;
            }
            const auto scale = actors.EnemyDamage();
            if (scale == 1.f || source != Unassigned)
                return;
            if (hit->Shooter && Actors::IsEnemy(*hit->Shooter))
                hit->Damage *= scale;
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
            const auto room = network.GetRoom();
            pending.Shooter = room.Local;
            pending.Participant = network.GetParticipant(pending.Shooter);
            pending.Load = load;
            pending.Count = 0;
            pending.Level = world->Level;
            pending.Type = weapon->ID;
            pending.Name = std::bit_cast<Identity>(weapon->Definition->Name);
            pending.Flags = (weapon->Suppressed ? 1 : 0) | (weapon->ScopeReady ? 2 : 0);
            capturing = true;
            original(gun);
            capturing = false;
            if (!pending.Count)
                return;
            if (room.Mode == Role::Guest)
                network.RequestAction(protocol::Action::Fire, static_cast<std::uint8_t>(pending.Type + 1));
            else
                Send(pending);
        });
        hooks.HookFunction(BulletPool::Spawn, [this](auto& original, GPointer<const Vector4> point, GPointer<BulletPool> pool, GPointer<FireMode> gun, GPointer<const Vector4> direction, float range, float speed, std::uint32_t flags)
        {
            if (!capturing || !point || !direction || pending.Count >= pending.Pellets.size())
                return original(point, pool, gun, direction, range, speed, flags);
            if (pending.Shooter)
            {
                // A guest predicts its local effects. Only the trigger edge crosses the connection.
                const auto launched = original(point, pool, gun, direction, range, speed, flags);
                if (launched)
                    pending.Count = 1;
                return launched;
            }
            const Pellet pellet{ *point, *direction };
            if (!original(point, pool, gun, direction, range, speed, flags))
                return false;
            pending.Pellets[pending.Count++] = pellet;
            pending.Range = range;
            pending.Speed = speed;
            pending.Mode = static_cast<std::uint8_t>(flags);
            return true;
        });
        return true;
    }

    void Combat::Send(Shot& shot)
    {
        const auto room = network.GetRoom();
        const auto size = offsetof(Shot, Pellets) + shot.Count * sizeof(Pellet);
        for (std::uint8_t i = 0; i < Capacity; ++i)
        {
            if (i == room.Local || i == shot.Shooter)
                continue;
            const auto* peer = network.GetSample(i);
            if (!peer || !peer->Ready || peer->Level != shot.Level)
                continue;
            shot.Target = peer->Load;
            network.Send(i, Stream::Shots, { reinterpret_cast<const std::uint8_t*>(&shot), size });
        }
    }

    void Combat::Receive(const Player& local, World& world, const Room& room)
    {
        if (room.Mode == Role::Host)
        {
            for (std::uint8_t slot = 1; slot < room.RouteLimit(); ++slot)
                if (shooters[slot].Participant)
                    Trigger(slot, world);
            return;
        }
        for (unsigned i = 0; i < 32; ++i)
        {
            Shot shot;
            const auto bytes = network.Receive(0, Stream::Shots, { reinterpret_cast<std::uint8_t*>(&shot), sizeof(shot) });
            if (!bytes || bytes > sizeof(shot))
                break;
            const auto slot = shot.Shooter;
            if (slot >= Capacity || slot == room.Local || !shot.Participant || shot.Participant != shooters[slot].Participant)
                continue;
            const auto* player = network.GetPlayer(slot);
            if (!player || !shot.Matches(bytes, *player, local))
                continue;
            source = slot;
            Fire(slot, shot, world);
            source = Unassigned;
        }
    }

    void Combat::Trigger(std::uint8_t slot, World& world)
    {
        const auto* player = network.GetPlayer(slot);
        const auto* pad = network.GetControls(slot);
        auto& shooter = shooters[slot];
        if (!player || !player->Playing || !player->Weapon || !pad || !actors.Simulated(slot) ||
            !(world.Timer.Time >= 0 && world.Timer.Time < 1.e8f))
            return;
        const auto now = static_cast<std::uint64_t>(std::round(static_cast<double>(world.Timer.Time) * 1000.));
        if (!shooter.Cadence.Ready(shooter.Participant, now) || !network.TakeAction(slot, protocol::Action::Fire))
            return;
        auto* database = WeaponDatabase::Get();
        const auto id = static_cast<std::uint8_t>(player->Weapon - 1);
        const auto* entry = database && id < Inventory::WeaponCount ? database->Definition(id) : nullptr;
        if (!entry || !entry->Optics || entry->Name == *ResourceKey::Encode("BG1_GRL") || entry->Name == *ResourceKey::Encode("BG1_RPG"))
            return;
        const auto& optics = *entry->Optics;
        const auto& data = optics.Player;
        const auto count = static_cast<unsigned>(std::max(1, data.Pellets));
        const bool sustained = shooter.Weapon == player->Weapon && now >= shooter.LastShot &&
                               static_cast<double>(now - shooter.LastShot) <= data.ShotInterval * 1000. + 50.;
        const auto start = sustained ? shooter.Burst : now;
        const float heat = data.HeatTime > 0 ? std::min(1.f, static_cast<float>(now - start) * .001f / data.HeatTime) : 0.f;
        const float width = sustained || count > 1 ? data.Spread + data.HeatSpread * heat : 0;
        Shot shot = {};
        shot.Shooter = slot;
        shot.Participant = shooter.Participant;
        shot.Load = player->Load;
        shot.Level = player->Level;
        shot.Name = std::bit_cast<Identity>(entry->Name);
        shot.Type = id;
        shot.Range = data.Range;
        const bool suppressed = player->Stance & Player::Suppressed;
        if (pad->Buttons & protocol::Controls::Aim)
            shot.Flags = 2;
        shot.SetBallistics(optics.AmmoKind, optics.FireType, data.Range, suppressed);
        if (!shot.Scatter(*player, count, width, spread) || !shooter.Cadence.Accept(shooter.Participant, now, data.ShotInterval) ||
            !armory.Fire(slot, id, suppressed))
            return;
        shooter.Weapon = player->Weapon;
        shooter.LastShot = now;
        shooter.Burst = start;
        source = slot;
        Fire(slot, shot, world);
        source = Unassigned;
        Send(shot);
    }

    void Combat::Fire(std::uint8_t slot, const Shot& shot, World& world)
    {
        auto* partner = actors.Partner(slot);
        if (!partner || !world.Definition)
            return;
        auto* database = WeaponDatabase::Get();
        const auto* entry = database && shot.Type < Inventory::WeaponCount ? database->Definition(shot.Type) : nullptr;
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
            weapon.Owner = GPointer<Character>::Of(partner);
            weapon.InventoryOwner = GPointer<black::Inventory>::Of(&partner->Carried);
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

    void Combat::Update(const Player& sample)
    {
        const auto room = network.GetRoom();
        auto* game = Game::Get();
        auto* world = sample.Ready && game && game->IsInMission() && !game->Next ? World::Get() : nullptr;
        const bool play = world && world->LoadState == UnitSlot::Ready && room.Local < Capacity && room.HasGuests();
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
        Cadence = {};
        Weapon = 0;
        Burst = LastShot = 0;
        if (Block)
            Block->Pool.Shots = {};
    }

    void Combat::Advance()
    {
        const auto room = network.GetRoom();
        const auto* local = network.GetSample(room.Local);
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
            if (!player || !player->Ready || player->Level != local->Level || !actors.Partner(slot))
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
        }
        Receive(*local, *world, room);
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            if (!shooters[slot].Participant)
                continue;
            source = slot;
            Step(slot, *world);
            source = Unassigned;
        }
    }
}
