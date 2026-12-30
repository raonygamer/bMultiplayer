#include <multiplayer/campaign/Actors.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/assets/Loader.hpp>
#include <foundry/black/CharacterModels.hpp>
#include <foundry/black/Collision.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Sound.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <utility>

namespace multiplayer::campaign
{
    using black::AIBrain;
    using black::AIManager;
    using black::Character;
    using black::CharacterPool;
    using black::World;
    using foundry::GPointer;

    namespace
    {
        /// USA 0xDF248 assigns layer 3 to the player. Layers 4 and 6 also hit
        /// invisible AI barriers across traversable ledges and floor openings.
        constexpr std::uint32_t PlayerLayer = 3;

        /// Selection of motion from the soldier's animation after the controller has moved the capsule.
        /// @note USA 0x1F0C3D loads the track into EAX for the character in EDI. With a track, even a
        ///       stationary crouch transition can replace the physics step at 0x1F0D26. The null path
        ///       retains the controller's displacement and the solver's contacts.
        constexpr foundry::game::CodeSite RootMotion[] = {
            { { 0x001F0C43 }, "85 C0 0F 84 ? ? ? ? 8B 48 0C 85 C9 0F 84 ? ? ? ? 8D 44" }
        };

        /// @param a Native position.
        /// @param b Target position.
        /// @return Squared separation in world units.
        float Distance(const black::Vector4& a, const black::Vector4& b)
        {
            const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
            return x * x + y * y + z * z;
        }

        /// @param position Remote coordinates.
        /// @return Whether the axes are finite and within the playable coordinate range.
        bool Bounded(std::span<const float> position)
        {
            return std::ranges::all_of(position, [](float value)
            {
                return std::abs(value) < 32768.f;
            });
        }
    }

    bool Pose::IsValid() const noexcept
    {
        return Key != Identity{} && !IsPartner(Key) && Bounded(Feet) && Bounded(Movement) && Bounded(Aim) &&
               std::ranges::all_of(Angles, [](float value)
        {
            return std::abs(value) < 3600.f;
        }) && Rate >= 0 &&
               Rate <= 30 && std::isfinite(Health);
    }

    Actors::Actors(API& service, const RoomSettings& rules) :
        settings(rules),
        network(service)
    {
    }

    Actors::~Actors()
    {
        foundry::GAllocator::Free(targetBlock);
    }

    bool Actors::IsEnemy(const Character& body) noexcept
    {
        return body.Type != Character::Player && !IsPartner(body.Object.Key) && body.Brain && body.Brain->Type >= AIBrain::FirstEnemy;
    }

    Character* Actors::Find(Identity key) noexcept
    {
        if (IsPartner(key))
        {
            if (const auto* pool = CharacterPool::Get())
                for (auto body : pool->Active())
                    if (body && body->Object.Key == key && body->Brain && body->Brain->IsRunning() && !body->Brain->Remove)
                        return body.Get();
            return nullptr;
        }
        auto* ai = AIManager::Get();
        if (ai && key != Identity{})
            for (auto& brain : ai->Brains)
                if (brain.IsRunning() && !brain.Remove && brain.Body->Object.Key == key)
                    return brain.Body.Get();
        return nullptr;
    }

    Character* Actors::Partner(std::uint8_t slot) const noexcept
    {
        if (!active || slot >= Capacity || !partners[slot].Body)
            return nullptr;
        auto* body = Find(PartnerKey(slot));
        return body && body == partners[slot].Body.Get() && body->LifeState == Character::Alive ? body : nullptr;
    }

    const PlayerFrame* Actors::Presentation(std::uint8_t slot) const noexcept
    {
        if (slot >= Capacity || !partners[slot].Participant || partners[slot].Participant != network.GetParticipant(slot) || !Partner(slot))
            return nullptr;
        return &partners[slot].Movement.GetFrame();
    }

    const Character* Actors::Simulated(std::uint8_t slot) const noexcept
    {
        const auto placement = network.GetPlacement(slot);
        if (!placement || placement != partners[slot].Placement || partners[slot].Participant != network.GetParticipant(slot))
            return nullptr;
        const auto* body = Partner(slot);
        return body && body->Collider ? body : nullptr;
    }

    bool Actors::IsFollowing() const noexcept
    {
        return active && authority && network.GetRoom().Mode == Role::Guest && authority == network.GetParticipant(0);
    }

    bool Actors::IsRemote(const Character& body) const noexcept
    {
        return active && (IsPartner(body.Object.Key) || (IsFollowing() && body.Type != Character::Player && body.Brain && body.Brain->IsRunning()));
    }

    bool Actors::YieldReinforcement(CharacterPool& pool, const Character* incoming, bool staleOnly)
    {
        const auto* world = World::Get();
        if (!world)
            return false;
        // A mission can request a controller while an earlier wave still
        // fights. Retire obsolete replicas or patrols first, far from players.
        const bool following = IsFollowing();
        GPointer<Character> selected{};
        bool protectedSlot = false;
        float farthest = -1.f;
        for (const auto body : pool.Active())
        {
            if (!body || body.Get() == incoming || !IsReinforcement(body->Object.Key) || !body->Brain || !body->Brain->IsRunning() || body->Brain->Remove)
                continue;
            const auto key = body->Object.Key;
            const auto* pose = following ? Lookup(key) : nullptr;
            const bool keep = following ? pose && !pose->Life && pose->Health > 0 : waves.Required(key);
            if (keep && (staleOnly || (selected && !protectedSlot)))
                continue;
            float distance = Distance(world->Local.Position, body->Position);
            for (std::uint8_t slot = 0; slot < Capacity; ++slot)
                if (const auto* player = Partner(slot))
                    distance = std::min(distance, Distance(player->Position, body->Position));
            if (keep == protectedSlot && distance <= farthest)
                continue;
            selected = body;
            protectedSlot = keep;
            farthest = distance;
        }
        if (!selected)
            return false;
        CharacterPool::Release(GPointer<CharacterPool>::Of(&pool), selected);
        return true;
    }

    bool Actors::YieldPartner(CharacterPool& pool, const Character* incoming)
    {
        // Only the fallback pool shares controllers. An extended partner
        // cannot free a mission controller and must survive a pending spawn.
        if (reserve.Extended(pool))
            return false;
        const auto* world = World::Get();
        if (!world || world->Transition || world->LoadState != black::UnitSlot::Ready)
            return false;
        PartnerState* selected = nullptr;
        float farthest = -1;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto* body = Partner(slot);
            if (!body || body == incoming)
                continue;
            const float distance = Distance(world->Local.Position, body->Position);
            if (distance > farthest)
            {
                selected = &partners[slot];
                farthest = distance;
            }
        }
        if (!selected)
            return false;
        const auto body = selected->Body;
        *selected = {};
        selected->Retry = lastUpdate + 1000;
        CharacterPool::Release(GPointer<CharacterPool>::Of(&pool), body);
        return true;
    }

    bool Actors::Install(foundry::HookGroup& hooks, const Life& life)
    {
        if (!black::WeaponRig::Request || !AIManager::Current || !AIBrain::Think || !CharacterPool::Current || !CharacterPool::Create || !CharacterPool::Release ||
            !CharacterPool::MakeRoom || !Character::RefreshCollider || !Character::Place || !Character::SetPosition || !black::CharacterModels::TypeKeys)
            return false;
        if (!black::CharacterSpawn::Create || !black::CharacterSpawn::Spawn || !black::CharacterSpawn::Update || !black::MissionObjects::Current)
            return false;
        if (!reserve.Install(hooks))
            foundry::Logger::Warn("multiplayer: extra controllers unavailable, sharing mission slots");
        if (!InstallPool(hooks) || !InstallFormation(hooks))
            return false;
        InstallView(hooks, life);
        if (!InstallWaves(hooks))
            return false;
        if (foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "partner root motion", RootMotion))
            hooks.HookInstruction(RootMotion[0].Address, [this](bjit::hook::InstructionContext& cpu)
            {
                using bjit::guest::Register;
                if (!active || !cpu.GetRegister(Register::EAX))
                    return;
                const GPointer<Character> body(cpu.GetRegister(Register::EDI));
                const auto slot = PartnerSlot(body->Object.Key);
                if (slot < partners.size() && partners[slot].Body == body && body->LifeState == Character::Alive && !body->Kinematic && network.GetRoom().Mode == Role::Host)
                    cpu.GetRegister(Register::EAX) = 0;
            });
        hooks.HookFunction(CharacterPool::Release, [this](auto& original, GPointer<CharacterPool> pool, GPointer<Character> body)
        {
            if (body && IsPartner(body->Object.Key))
            {
                auto& seat = partners[PartnerSlot(body->Object.Key)];
                if (seat.Body == body && seat.StanceRate > 0)
                    body->StanceRate = std::exchange(seat.StanceRate, 0.f);
                if (seat.Body == body && seat.Diameter > 0)
                {
                    body->Diameter = seat.Diameter;
                    if (body->CollisionShape)
                        Character::RefreshCollider(body);
                    seat.Diameter = 0;
                }
            }
            original(pool, body);
        });
        hooks.HookFunction(black::WeaponRig::Request, [this](auto& original, GPointer<black::WeaponRig> rig, GPointer<black::AnimationRequest> request)
        {
            if (!active || !rig || !request)
                return original(rig, request);
            if ((request->Kind == black::AnimationRequest::Fire || request->Kind == black::AnimationRequest::Reload) && rig->Owner)
            {
                const auto slot = PartnerSlot(rig->Owner->Object.Key);
                if (slot < partners.size() && partners[slot].Body == rig->Owner && rig->Owner->Rig == rig && partners[slot].Model)
                {
                    const auto saved = std::exchange(*request, black::AnimationRequest{});
                    original(rig, request);
                    *request = saved;
                    return;
                }
            }
            if (request->Kind == black::AnimationRequest::Hit && network.GetRoom().Mode == Role::Host)
                Record(*rig, *request);
            if (request->Kind == black::AnimationRequest::Reload && rig->Owner && rig->Owner->Type != Character::Player)
            {
                const auto& body = *rig->Owner;
                const auto held = body.Carried.Weapon;
                const auto* world = World::Get();
                if (world && body.Brain && body.Brain->Index < soldiers.size() && !IsPartner(body.Object.Key) && held && held->Definition)
                {
                    const auto key = held->Definition->Name;
                    if (const auto* source = library.Find(held->ID, key))
                    {
                        auto& motion = soldiers[body.Brain->Index];
                        motion.Bind(body.Object.Key, key, world->Timer.Time);
                        motion.Reload(*source, world->Timer.Time);
                    }
                }
            }
            // The weapon simulation finished at 0x1F08AD. Substitute only
            // the pose, leaving damage, ammunition and projectiles to the
            // corresponding network handlers.
            if (!request->Kind)
            {
                if (const auto action = PartnerAction(*rig, *request))
                {
                    const auto saved = *request;
                    *request = {};
                    request->Kind = action;
                    original(rig, request);
                    *request = saved;
                    return;
                }
            }
            original(rig, request);
        });
        hooks.HookFunction(AIBrain::Think, [this](auto& original, GPointer<AIBrain> brain)
        {
            if (!active || !brain || !brain->IsRunning() || brain->Remove || brain->Body->LifeState != Character::Alive || !Drive(*brain))
                original(brain);
        });
        // The last point with all six directions in SH_AR_S_MOV and
        // TM_AR_S_MOV is 2.8 m/s. Above it the game crossfades to a sprint
        // straight ahead. Advance only the gait clip at the actual stride rate.
        constexpr foundry::game::CodeSite Stride[] = { { { 0x0018027A }, "52 E8 ? ? ? ? 83 C4 08 57 8B C6 88 9E B7 00 00 00 E8 ? ? ? ?" } };
        if (foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "partner gait", Stride))
        {
            directional = true;
            hooks.HookInstruction(Stride[0].Address, [this](bjit::hook::InstructionContext& cpu)
            {
                if (!active)
                    return;
                using bjit::guest::Register;
                const GPointer<black::AnimationController> rig(cpu.GetRegister(Register::ESI));
                if (!rig || !rig->Owner)
                    return;
                const auto slot = PartnerSlot(rig->Owner->Object.Key);
                if (slot >= Capacity || partners[slot].Body != rig->Owner || !rig->Owner->Brain)
                    return;
                const float blend = rig->Owner->Brain->Rate;
                const float actual = partners[slot].Movement.GetFrame().Speed;
                if (!(blend > .1f && actual > blend))
                    return;
                const auto& name = rig->Name;
                const std::string_view clip(name, std::find(name, name + sizeof(name), '\0'));
                if (clip.ends_with("_S_MOV"))
                {
                    // The pushed delta belongs to the animation sampler. EDI
                    // remains the normal simulation delta for all other work.
                    const GPointer<float> elapsed(cpu.GetRegister(Register::ESP));
                    *elapsed *= actual / blend;
                }
            });
        }
        if (AIBrain::Animate)
            hooks.HookFunction(AIBrain::Animate, [this](auto& original, GPointer<GPointer<Character>> owner)
            {
                auto* body = active && owner ? owner->Get() : nullptr;
                auto* brain = body && (IsPartner(body->Object.Key) || Lookup(body->Object.Key)) ? body->Brain.Get() : nullptr;
                if (!brain || !brain->IsRunning())
                    return original(owner);
                const auto speed = brain->Speed;
                const auto gait = brain->Locomotion;
                const auto measured = body->MeasuredSpeed;
                body->MeasuredSpeed = brain->Rate;
                brain->Speed = brain->Rate;
                // Stay in the ready branch at rest. Otherwise a partner
                // periodically shifts weight and looks away like an idle AI.
                brain->Locomotion = IsPartner(body->Object.Key) || brain->Rate > .1f;
                original(owner);
                brain->Speed = speed;
                brain->Locomotion = gait;
                body->MeasuredSpeed = measured;
            });
        return InstallPerception(hooks);
    }

    void Actors::Spawn(World& world, std::uint8_t slot, const Player& player)
    {
        auto* pool = CharacterPool::Get();
        auto* ai = AIManager::Get();
        if (!pool || !ai || !world.GunSounds || !world.GunSounds->Characters)
            return;
        constexpr std::array Types = { 30u, 29u, 31u, 37u, 36u, 38u, 39u, 41u, 42u, 40u };
        const auto type = std::ranges::find_if(Types, [&](unsigned value)
        {
            return world.GunSounds->Characters->Has(value) && pool->Types[value].Body;
        });
        if (type == Types.end())
            return;
        const auto extra = reserve.Acquire(*ai, *pool);
        if (pool->Count >= pool->Capacity || FreeBehaviours(*ai) < (extra ? 1u : 2u) || (!extra && (reserve.Extended(*pool) || !ai->Free)))
            return;
        if (extra)
        {
            const auto* physics = black::PhysicsSystem::Get();
            const auto* solver = physics ? physics->Active.Get() : nullptr;
            if (!solver || !solver->World || !solver->World->FreeBodies || solver->AssemblyCount >= solver->AssemblyCapacity || solver->FixtureCount >= solver->FixtureCapacity)
                return;
        }
        else
        {
            spawning = true;
            const bool available = CharacterPool::MakeRoom(GPointer<CharacterPool>::Of(pool));
            spawning = false;
            if (!available)
                return;
        }
        // The native constructor copies the source's key and links. Keep its transform aligned.
        // BLACK retains the placement pointer at Character + 0x31C (0x1AF988).
        auto& allocation = placements[slot];
        if (!allocation)
            allocation = foundry::GAllocator::Allocate(0x90);
        if (!allocation)
            return;
        auto source = allocation.As<black::ScriptObject>();
        auto start = GPointer<black::CharacterStart>((allocation.GetAddress() + 0x4F) & ~15u);
        *source = {};
        source->Key = PartnerKey(slot);
        *start = {};
        start->Position = { player.Feet[0], player.Feet[1], player.Feet[2], 1 };
        constexpr std::uint64_t Rifle = 0x5446127AD7970000ull;
        // Create pops exactly one controller. A partner does not consume an AI turn.
        if (extra)
        {
            extra->NextFree = ai->Free;
            ai->Free = extra;
        }
        auto brain = CharacterPool::Create(source, GPointer<std::uint32_t>::Of(&ai->SpawnContext), *type, 1, 0, 0, start, Rifle, 0, {}, 0, UINT32_MAX, 0);

        if (extra && ai->Free == extra)
            ai->Free = extra->NextFree;
        if (!brain || !brain->Body)
            return;
        if (extra)
            reserve.Place(*pool, *brain);
        auto body = brain->Body;
        partners[slot].StanceRate = std::exchange(body->StanceRate, world.Local.StanceRate);
        if (body->CollisionShape && body->Diameter != Character::PlayerDiameter)
        {
            partners[slot].Diameter = body->Diameter;
            body->Diameter = Character::PlayerDiameter;
            Character::RefreshCollider(body);
        }
        body->Group = 0;
        body->Health = std::numeric_limits<float>::max();
        body->Kinematic = network.GetRoom().Mode != Role::Host;
        partners[slot].Participant = network.GetParticipant(slot);
        partners[slot].Placement = network.GetPlacement(slot);
        partners[slot].Body = body;
        partners[slot].Weapon = 0;
        partners[slot].Model = nullptr;
        partners[slot].NextModel = 0;
        foundry::Logger::Info("multiplayer: partner {} actor {} type {} at {:.1f} {:.1f} {:.1f}", slot, brain->Index, *type, player.Feet[0], player.Feet[1], player.Feet[2]);
    }

    bool Actors::PrepareTarget()
    {
        if (!target)
        {
            targetBlock = foundry::GAllocator::Allocate(31);
            if (!targetBlock)
                return false;
            target = GPointer<black::Vector4>((targetBlock.GetAddress() + 15) & ~15u);
        }
        return true;
    }

    void Actors::Move(Character& body, Vector feet, float yaw, float weight)
    {
        if (!PrepareTarget())
            return;
        *target = { feet[0], feet[1], feet[2], body.Position[3] };
        const float distance = Distance(body.Position, *target);
        if (distance < .000001f)
            return;
        auto actor = GPointer<Character>::Of(&body);
        if (distance > 4.f)
        {
            (*target)[3] = yaw;
            Character::Place(actor, target);
            return;
        }
        const float step = std::clamp(weight, 0.f, 1.f);
        for (unsigned i = 0; i < 3; ++i)
            (*target)[i] = std::lerp(body.Position[i], feet[i], step);
        Character::SetPosition(actor, target);
    }

    void Actors::PlayerContacts(bool hosting) noexcept
    {
        if (!hosting && !contacts)
            return;
        const auto* system = black::PhysicsSystem::Current ? black::PhysicsSystem::Get() : nullptr;
        const auto layers = system && system->Active ? system->Active->Layers : nullptr;
        if (contacts != layers)
        {
            contacts = nullptr;
            changedContacts = false;
        }
        // BLACK excludes player/soldier and soldier/soldier pairs. Two
        // coincident player shapes (e.g. a shared spawn) otherwise enter a
        // narrow phase that expects distinct centres at USA 0x71CDF.
        if (hosting && layers)
        {
            const auto prior = layers->SetExcluded(PlayerLayer, PlayerLayer, true);
            if (prior)
            {
                contacts = layers;
                changedContacts |= !*prior;
            }
        }
        else if (contacts)
        {
            if (changedContacts)
                contacts->SetExcluded(PlayerLayer, PlayerLayer, false);
            contacts = nullptr;
            changedContacts = false;
        }
    }

    void Actors::Track(World& world, std::uint8_t slot, const Player* player, std::uint64_t now)
    {
        auto& state = partners[slot];
        auto* body = Partner(slot);
        const auto& room = network.GetRoom();
        const auto host = room.Mode == Role::Host;
        const auto participant = network.GetParticipant(slot);
        const bool valid = (!state.Participant || state.Participant == participant) && (!host || network.GetPlacement(slot)) &&
                           player && player->Ready && player->InMission && !player->Down && player->Level == world.Level &&
                           Bounded(player->Feet) && Bounded(player->Movement) && std::abs(player->Yaw) <= 360 && std::abs(player->Pitch) <= 91;
        // The two titles switch buffers on different ticks. Keep the living
        // actor at the gate until we can apply a pose in the same unit.
        if (!host && body && valid && state.Movement.Crossing(*player, participant, world.Unit))
            return;
        if (!valid || player->Unit != world.Unit)
        {
            if (body)
                if (auto* pool = CharacterPool::Get())
                    CharacterPool::Release(GPointer<CharacterPool>::Of(pool), state.Body);
            state = {};
            return;
        }
        if (!body)
        {
            if (auto* existing = Find(PartnerKey(slot)); existing && existing->LifeState == Character::Alive)
            {
                state.Body = GPointer<Character>::Of(existing);
                body = existing;
            }
        }
        if (!body && now >= state.Retry)
        {
            // The loading screen places every guest at the same campaign
            // spawn. Do not create a soldier through the local camera.
            const auto& p = player->Feet;
            if (player->Joining || (!host && Distance(world.Local.Position, { p[0], p[1], p[2], 0 }) < .25f))
                return;
            state.Retry = now + 1000;
            Spawn(world, slot, *player);
            body = Partner(slot);
        }
        if (!body)
            return;
        if (host && network.GetPlacement(slot) != state.Placement)
        {
            if (!PrepareTarget())
                return;
            *target = { player->Feet[0], player->Feet[1], player->Feet[2], player->Yaw };
            Character::Place(state.Body, target);
            body->VerticalSpeed = 0;
            body->PreviousPosition = body->Position;
            state.Placement = network.GetPlacement(slot);
            state.Movement = {};
            state.Climb.Reset();
            state.Reach = {};
            state.Arms = {};
            state.Cues = {};
        }
        state.Participant = participant;
        // BLACK reassigns the layer whenever it rebuilds an assembly. Leave
        // the soldier's character type and AI controller intact.
        if (const auto collider = body->Collider; host && contacts && collider && collider->Owner == state.Body && collider->Assembly && collider->Assembly->Layer != PlayerLayer)
            collider->Assembly->Layer = PlayerLayer;
        if (host)
            state.Movement.UpdateLocal(*player, now, state.Participant);
        else
            state.Movement.Update(*player, now - network.GetSampleAge(slot), now, state.Participant);
        if (reserve.Owns(body->Brain))
            Drive(*body->Brain);
        if (state.Weapon != player->Weapon)
        {
            state.Arms = {};
            state.Cues = {};
        }
        Equip(state, player->Weapon, now);
        ArmSample sample;
        if (network.Receive(slot, Stream::Arms, { reinterpret_cast<std::uint8_t*>(&sample), sizeof(sample) }) == sizeof(sample))
            state.Arms.Push(*player, sample, now);
        if (auto gun = body->Carried.Weapon)
        {
            gun->Suppressed = (player->Stance & Player::Suppressed) != 0;
            ArmPose pose;
            if (!room.IsDedicatedServer() && gun->Definition && gun->ID + 1 == player->Weapon && state.Arms.Read(now, pose))
                if (const auto* clips = library.Find(gun->ID, gun->Definition->Name))
                    foley.Play(*body, clips->Sounds, state.Cues.Advance(clips->Sounds.Events, pose.Clock, now));
        }
        if (!host)
        {
            const auto& frame = state.Movement.GetFrame();
            Move(*body, frame.Feet, frame.Yaw, 1.f);
        }
    }

    void Actors::PartnerShot(std::uint8_t slot, std::uint8_t id) noexcept
    {
        if (slot < partners.size() && partners[slot].Weapon == id + 1)
            partners[slot].Cues.Discharge(lastUpdate);
    }

    void Actors::Equip(PartnerState& state, std::uint8_t weapon, std::uint64_t now)
    {
        auto attachments = state.Body->Attachments;
        if (!attachments || !Character::SetWeaponModel || !black::WeaponDatabase::Current)
            return;
        if (state.Weapon == weapon && state.Model == attachments->Weapon && (!weapon || state.Model || now < state.NextModel))
            return;

        // SetWeaponModel leaves the previous attachment intact when the level lacks the new gun.
        attachments->Weapon = nullptr;
        state.Model = nullptr;
        state.Sidearm = false;
        state.Weapon = weapon;
        state.Reach = {};
        state.NextModel = now + 1000;
        auto* table = black::WeaponDatabase::Get();
        const auto* entry = table && weapon ? table->Definition(weapon - 1) : nullptr;
        if (!entry)
            return;
        const auto name = entry->Name;
        state.Action = 0;
        // Models and voices live in different dictionaries. A level can
        // contain a pickup without a matching AI voice (e.g. Veblensk's M249).
        if (!requested.test(weapon))
        {
            requested.set(weapon);
            auto& supply = foundry::GetRuntime().GetAssets();
            (void)supply.RequireWeapon(name);
            if (name == *black::ResourceKey::Encode("BG1_BNS"))
                (void)supply.RequireWeapon(*black::ResourceKey::Encode("BG1_GRL"));
        }
        Character::SetWeaponModel(state.Body, name);
        state.Model = attachments->Weapon;
        state.Sidearm = IsSidearm(name);
        if (state.Model)
        {
            PrepareGrip(PartnerSlot(state.Body->Object.Key));
            parts[weapon].Prepare(name, state.Model);
        }
        // BLACK reads the held instance again when it updates an attached
        // effect. Swap in place like 0x1E88B9, retaining the inventory slot.
        const auto held = state.Body->Carried.Weapon;
        if (state.Model && held && held->ID != weapon - 1 && black::WeaponInstance::Release && black::WeaponInstance::Initialize)
        {
            black::WeaponInstance::Release(held);
            black::WeaponInstance::Initialize(weapon - 1, state.Body, held, 0);
        }
    }

    const Pose* Actors::Lookup(Identity key) const noexcept
    {
        for (std::size_t i = 0; i < count; ++i)
            if (poses[i].Key == key)
                return &poses[i];
        return nullptr;
    }

    Actors::Control& Actors::ControlFor(AIBrain& brain, const Pose* pose) noexcept
    {
        const auto key = brain.Body->Object.Key;
        auto& control = controls[brain.Index];
        if (control.Key != key || control.Body != brain.Body)
            control = { key, brain.Body, 0, brain.Body->Kinematic };
        if (pose && control.Generation != pose->Hit.Generation())
        {
            control = { key, brain.Body, 0, control.Kinematic };
            control.Generation = pose->Hit.Generation();
        }
        return control;
    }

    bool Actors::Drive(AIBrain& brain)
    {
        auto& body = *brain.Body;
        const auto key = body.Object.Key;
        const bool partner = IsPartner(key);
        if (!partner && (!IsFollowing() || key == Identity{} || brain.Index >= controls.size()))
            return false;

        // The original Think clears these requests each tick. Grenades arrive as projectile events.
        brain.ClearActions();
        if (partner)
        {
            const auto slot = PartnerSlot(key);
            const auto* player = network.GetPlayer(slot);
            if (!player || !Bounded(player->Movement))
                return true;
            const auto& frame = partners[slot].Movement.GetFrame();
            brain.Angles = { frame.Yaw, frame.Yaw, frame.Yaw, -std::clamp(frame.Pitch, -90.f, 90.f) };
            brain.Crouch = player->Stance & Player::Crouched;
            if (network.GetRoom().Mode == Role::Host)
            {
                // USA 0x1F0A53..0x1F0B79 integrates Speed * Move and gravity
                // against this character's registered collision body.
                body.Kinematic = 0;
                brain.Angles = { player->Yaw, player->Yaw, player->Yaw, -player->Pitch };
                if (player->Playing && !player->Down && body.Collider && network.GetSampleAge(slot) <= InputLifetime)
                {
                    brain.Move = { player->Movement[0], 0, player->Movement[2], 0 };
                    brain.Speed = player->Speed;
                    brain.Direction = brain.Move;
                    partners[slot].Climb.Update(body, brain.Move, brain.Speed);
                    brain.Rate = directional ? frame.GaitSpeed() : player->Speed;
                }
                return true;
            }
            if (player->Playing && network.GetSampleAge(slot) <= InputLifetime)
            {
                brain.Direction = { frame.Direction[0], 0, frame.Direction[2], 0 };
                brain.Rate = directional ? frame.GaitSpeed() : frame.Speed;
            }
        }
        else
        {
            const auto* pose = Lookup(key);
            auto& control = ControlFor(brain, pose);
            if (pose)
            {
                brain.Angles = pose->Angles;
                brain.Crouch = pose->Crouch != 0;
                if (!suspended)
                {
                    brain.Fire = pose->Fire;
                    brain.Rate = pose->Rate;
                    brain.Direction = { pose->Movement[0], 0, pose->Movement[1], 0 };
                    Act(brain, control, *pose);
                }
            }
        }
        body.Kinematic = 1;
        return true;
    }

    void Actors::Update(const Player& local, std::uint64_t now, bool sample)
    {
        lastUpdate = now;
        auto* world = local.Ready ? World::Get() : nullptr;
        auto* game = black::Game::Get();
        const auto room = network.GetRoom();
        if (room.Mode == Role::Host || room.Mode == Role::Guest)
            library.Start();
        if (room.Mode != Role::Host || !game || !game->IsInMission() || game->Next)
        {
            waves.Reset();
            nextWave = 0;
        }
        if (!world || !game || !game->IsInMission() || game->Next || world->LoadState != black::UnitSlot::Ready || !world->Definition || !AIManager::Get())
        {
            PlayerContacts(false);
            authority = 0;
            suspended = false;
            controls = {};
            retired = {};
            wounds = {};
            active = false;
            partners = {};
            count = 0;
            return;
        }
        if (world->Transition)
            return;
        if (authority && (room.Mode != Role::Guest || authority != network.GetParticipant(0)))
            Restore();
        if (!active || local.Load != load)
        {
            partners = {};
            count = 0;
            authority = 0;
            suspended = false;
            controls = {};
            retired = {};
            wounds = {};
            soldiers = {};
            prepared.fill(nullptr);
            nextGeneration = 0;
            requested.reset();
            for (auto& part : parts)
                part.Reset();
            for (auto& model : models)
                model.Reset();
            load = local.Load;
        }
        active = true;
        PlayerContacts(room.Mode == Role::Host && room.HasGuests());
        if (room.Mode == Role::Host)
            ForgetFallen(*world, room);
        if (sample && room.GetLocalPlayer() < Capacity && local.Playing && local.Weapon && !local.Down && !local.Joining && (room.Members & ~(1u << room.Local)))
            SendArms(local, world->Local, room);
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            if (slot != room.Local && (partners[slot].Body || (room.Members & (1 << slot))))
                Track(*world, slot, network.GetPlayer(slot), now);
        active = room.Mode == Role::Host || room.Mode == Role::Guest;
        if (!active || !room.HasGuests())
            reserve.Restore();
        if (!waves.Empty() && room.Mode == Role::Host && local.Playing && now >= nextWave)
            Reinforce(*world);
        if (sample && room.Mode == Role::Host && room.HasGuests())
            Send(local);
        if (room.Mode == Role::Guest)
            Receive(*world, now);
        else
            count = 0;
    }
}
