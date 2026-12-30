#include "Scenario.hpp"

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Melee.hpp>
#include <multiplayer/campaign/Player.hpp>
#include <multiplayer/campaign/SpawnRate.hpp>
#include <multiplayer/protocol/Mission.hpp>
#include <multiplayer/ui/ChatScene.hpp>
#include <multiplayer/ui/Lobby.hpp>

#include <foundry/Features.hpp>
#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/debug/MissionTools.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>
#include <foundry/black/AI.hpp>
#include <foundry/black/AreaTrigger.hpp>
#include <foundry/black/Collision.hpp>
#include <foundry/black/CombatFrames.hpp>
#include <foundry/black/Display.hpp>
#include <foundry/black/MissionObjects.hpp>
#include <foundry/black/Objective.hpp>
#include <foundry/black/PickupManager.hpp>
#include <foundry/black/PickupModel.hpp>
#include <foundry/black/Profile.hpp>
#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/SceneEffects.hpp>
#include <foundry/black/Sound.hpp>
#include <foundry/black/SoundQueue.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/fixes/PickupPool.hpp>
#include <foundry/ui/debug/DebugWorkspace.hpp>
#include <foundry/ui/screens/DifficultyScene.hpp>
#include <foundry/ui/screens/OperatorProfileScene.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <numbers>
#include <utility>

namespace multiplayer::tests
{
    using foundry::fixes::PickupPool;
    using namespace black;
    using namespace foundry::debug::http;

    Scenario::Scenario(session::Session& service, campaign::WorldEvents& campaign, campaign::Armory& supplies, foundry::HookGroup& hooks) :
        profile(foundry::GetRuntime().GetEvents().Subscribe<foundry::ui::screens::OperatorProfileBuilding>([this](const auto& event)
    {
        statistics.clear();
        for (const auto& row : event.Stats)
            statistics.emplace(row.ID, row.Value.Value);
    })),
        preview(foundry::GetRuntime().GetEvents().Subscribe<foundry::ui::screens::DifficultyPreview>([this](const auto& event)
    {
        difficulty = event.Choice.Button.ID;
    })),
        command("bmultiplayer", "scenario", ModCommand::Effect::Change, "Exercise a native co-op transition or inspect the party on a disposable test profile.", [this, &service, &campaign, &supplies](const Command& request) -> JSON
    {
        const auto action = request.Arguments.value("action", "status");
        const auto room = service.GetRoom();
        auto* game = Game::Get();
        auto* world = game && game->IsInMission() ? World::Get() : nullptr;
        JSON result = { { "slot", room.GetLocalPlayer() }, { "dedicated", room.Dedicated }, { "members", room.Members }, { "actions", campaign::PlayerSampler::Actions() } };
        if (action == "kit-effects")
            return { { "calls", kitEffects } };
        if (action == "chat")
        {
            const auto& scenes = foundry::GetRuntime().GetScenes();
            result["editing"] = dynamic_cast<const ui::ChatScene*>(scenes.GetTop()) != nullptr;
            result["captured"] = scenes.CapturesInput();
            result["history"] = JSON::array();
            for (std::size_t i = 0; const auto* line = service.GetChat().Get(i); ++i)
                result["history"].push_back({ { "name", line->Name }, { "text", line->Text }, { "style", line->Kind } });
            return result;
        }
        if (action == "debug_menu")
        {
            auto& runtime = foundry::GetRuntime();
            const auto& scenes = runtime.GetScenes();
            const auto* menu = dynamic_cast<const foundry::ui::debug::DebugWorkspace*>(scenes.GetTop());
            const auto& player = runtime.GetMissionTools().GetPlayer();
            result["workspace"] = menu != nullptr;
            result["editing"] = menu && menu->IsInteractive();
            result["scenes"] = scenes.GetSize();
            result["invulnerable"] = player.IsInvulnerable();
            result["endless"] = player.HasEndlessAmmo();
            result["guest"] = room.Mode == Role::Guest;
            return result;
        }
        if (action == "career")
        {
            const auto* progress = CampaignProgress::Get();
            const auto* weights = Completion::Weights.Get();
            if (!progress || !weights)
                return { { "error", "career data unavailable" } };
            result["statistics"] = statistics;
            result["results"] = JSON::array();
            result["unlocked"] = JSON::array();
            result["weights"] = *weights;
            for (const auto& tier : progress->Missions)
            {
                for (const auto& mission : tier)
                {
                    result["results"].push_back(static_cast<int>(mission.Result));
                    result["unlocked"].push_back(mission.Unlocked != 0);
                }
            }
            return result;
        }
        if (action == "defence")
        {
            watching = request.Arguments.value("start", false);
            interrupt = watching && room.Mode == Role::Host && request.Arguments.value("interrupt", false);
            if (watching)
            {
                observed.clear();
                interrupted = 0;
                continued = false;
                reacquired = false;
                casualtyCount = 0;
                return { { "watching", true } };
            }
            result["actors"] = JSON::array();
            result["arrivals"] = JSON::array();
            for (const auto& [key, arrival] : observed)
            {
                result["actors"].push_back({ key, arrival.Source });
                result["arrivals"].push_back({ key, arrival.Feet });
            }
            result["interrupted"] = interrupted;
            result["continued"] = continued;
            result["reacquired"] = reacquired;
            const auto count = std::min(casualtyCount, casualties.size());
            result["total"] = casualtyCount;
            result["deaths"] = JSON::array();
            for (auto index = casualtyCount - count; index < casualtyCount; ++index)
            {
                const auto& death = casualties[index % casualties.size()];
                result["deaths"].push_back({ { "key", death.Victim }, { "slot", death.Seat } });
            }
            return result;
        }
        if (action == "rules")
        {
            const auto rules = ServerRules::Decode(service.GetValue(ServerRules::Channel));
            if (!rules)
                return JSON::object();
            return { { "enemy_damage", ServerRules::Scale(rules->EnemyDamage) }, { "enemy_health", ServerRules::Scale(rules->EnemyHealth) }, { "enemy_count", ServerRules::Scale(rules->EnemyCount) }, { "friendly_fire", rules->FriendlyFire }, { "respawn_health_percent", rules->RespawnHealth }, { "exclusive", rules->Exclusive }, { "m16a2", static_cast<int>(rules->M16A2) }, { "ammo", static_cast<int>(rules->Infinite) } };
        }
        if (action == "lobby")
        {
            result["port"] = room.Port;
            result["operator"] = room.Control.Operator;
            result["waiting"] = room.Control.Waiting;
            if (const auto* front = FrontEnd::Get())
                result["attract"] = front->AllowAttractMode != 0;
            result["callsigns"] = JSON::array();
            for (std::uint8_t i = 0; i < Capacity; ++i)
                if (const auto* peer = service.GetPlayer(i))
                    result["callsigns"].push_back(peer->Name.data());
            result["difficulty"] = difficulty;
            if (room.Mode == Role::Guest && room.Local == Unassigned)
                result["admission"] = ui::Admission(room.Error);
            result["offers"] = JSON::array();
            for (const auto& offer : service.GetOffers())
                result["offers"].push_back({ { "address", offer.Address.data() }, { "name", offer.Name.data() }, { "full", offer.Full }, { "different", offer.Different } });
            return result;
        }
        if (action == "ordnance")
        {
            const auto report = [](const Ordnance& sample) -> JSON
            {
                return { { "hand", sample.Hand }, { "launcher", sample.Launcher }, { "rockets", sample.Rockets }, { "detonated", sample.Detonated }, { "impact", sample.Impact }, { "frame", sample.Frame }, { "velocity", sample.Velocity }, { "effect", sample.Effect } };
            };
            // Capture all sides on one title tick, including a replay that hit
            // a wall and disappeared between two live projectile inspections.
            Ordnance total;
            auto sides = JSON::array();
            for (const auto& entry : ordnance)
            {
                sides.push_back(report(entry));
                total.Hand += entry.Hand;
                total.Launcher += entry.Launcher;
                total.Rockets += entry.Rockets;
                total.Detonated += entry.Detonated;
            }
            total.Impact = ordnance[lastImpact].Impact;
            result = report(total);
            result["sides"] = std::move(sides);
            return result;
        }
        if (action == "gunfire")
            return { { "flashes", flashes }, { "tracers", tracers }, { "sounds", sounds }, { "noises", noises } };
        if (action == "trigger")
        {
            const auto weapon = request.Arguments.value("weapon", unsigned(campaign::Inventory::WeaponCount));
            return { { "sent", weapon < campaign::Inventory::WeaponCount &&
                                   service.RequestAction(protocol::Action::Fire, static_cast<std::uint8_t>(weapon + 1)) } };
        }
        if (action == "balance")
        {
            const auto slot = request.Arguments.value("slot", unsigned(Capacity));
            const auto* stock = slot < Capacity ? supplies.Balance(static_cast<std::uint8_t>(slot)) : nullptr;
            if (!stock)
                return { { "ok", false } };
            result["slots"] = JSON::array();
            for (std::uint8_t id = 0; id < campaign::Inventory::WeaponCount; ++id)
                if (stock->Has({ campaign::ItemKind::Weapon, id, 0 }))
                    result["slots"].push_back({ id, stock->Loaded(id), stock->Secondary(id) });
            for (unsigned i = 0; i < campaign::Inventory::AmmoCount; ++i)
                result["ammo"].push_back(stock->Reserve(i));
            result["packs"] = stock->Packs();
            result["time"] = supplies.Time();
            result["ready"] = supplies.Ready(static_cast<std::uint8_t>(slot));
            return result;
        }
        if (action == "issue")
        {
            const auto slot = request.Arguments.value("slot", unsigned(Capacity));
            const auto id = request.Arguments.value("weapon", unsigned(campaign::Inventory::WeaponCount));
            if (!slot || slot >= Capacity || room.Mode != Role::Host || !service.GetPlayer(slot) || id >= campaign::Inventory::WeaponCount)
                return { { "ok", false } };
            supplies.Issue(static_cast<std::uint8_t>(slot), { campaign::ItemKind::Weapon, static_cast<std::uint8_t>(id), request.Arguments.at("rounds").get<std::uint16_t>() }, request.Arguments.value("secondary", 0u));
            return { { "ok", true } };
        }
        if (action == "locomotion")
        {
            const auto index = request.Arguments.value("slot", unsigned(Capacity));
            if (!world || index >= Capacity)
                return result;
            const auto slot = static_cast<std::uint8_t>(index);
            const auto* player = service.GetPlayer(slot);
            if (!player)
                return result;
            result["position"] = player->Feet;
            result["view"] = player->View;
            result["crouched"] = (player->Stance & Player::Crouched) != 0;
            if (slot == room.Local)
            {
                const auto& local = world->Local;
                result["height"] = local.Height;
                result["brainSpeed"] = local.Controls.Speed;
            }
            const auto& shot = bullets[slot];
            result["bullet"] = { { "sequence", shot.Sequence }, { "origin", shot.Origin }, { "direction", shot.Direction }, { "reach", shot.Reach } };
            if (const auto* display = black::Display::Get(); display && display->Camera.Render)
            {
                const auto& projection = display->Camera.Render->Projection;
                auto projected = projection[3].Direction;
                for (unsigned i = 0; i < 3; ++i)
                    for (unsigned axis = 0; axis < 3; ++axis)
                        projected[axis] += player->View[3][i] * projection[i].Direction[axis];
                result["screen_side"] = projected[0] - projected[2] * .5f;
            }
            result["yaw"] = player->Yaw;
            result["pitch"] = player->Pitch;
            result["speed"] = player->Speed;
            result["placement"] = service.GetPlacement(slot);
            result["spawning"] = service.NeedsSpawn(slot);
            result["age"] = service.GetSampleAge(slot);
            result["time"] = world->Timer.Time;
            result["equipment"] = player->Weapon;
            result["recovered"] = supplies.Ready(slot);
            if (const auto target = request.Arguments.value("target", std::uint64_t{}))
                if (const auto* body = campaign::Actors::Find(std::bit_cast<campaign::Identity>(target)))
                {
                    const auto& feet = body->Position;
                    const auto hit = campaign::Melee::Contact(player->View[3], player->View[2], { feet[0], feet[1], feet[2] }, body->Diameter, body->Height);
                    result["shape"] = { body->Diameter, body->Height };
                    result["feet"] = feet;
                    result["reaches"] = hit.has_value();
                    if (hit)
                    {
                        campaign::Sightline sight;
                        WorldHit block = {};
                        const bool clear = sight.Clear(*world, player->View[3], *hit, &block);
                        result["exposed"] = clear;
                        if (!clear)
                            result["obstacle"] = { block.Fraction, block.Sector, bool(block.Entity), block.Material, block.Flags, block.Point };
                        result["point"] = *hit;
                    }
                }
            result["joining"] = player->Joining;
            result["ready"] = player->Ready;
            result["down"] = player->Down;
            result["playing"] = player->Playing;
            if (const auto* pad = service.GetControls(slot))
                result["pad"] = { pad->Strafe, pad->Forward, pad->Yaw, pad->Pitch, float(pad->Buttons) };
            if (const auto* actor = campaign::Actors::Find(PartnerKey(slot)))
            {
                result["body"] = actor->Position;
                result["height"] = actor->Height;
                result["diameter"] = actor->Diameter;
                result["vertical"] = actor->VerticalSpeed;
                result["kinematic"] = actor->Kinematic;
                result["collider"] = actor->Collider.GetAddress();
                if (actor->Collider && actor->Collider->Assembly && world->Local.Collider && world->Local.Collider->Assembly)
                {
                    result["layer"] = actor->Collider->Assembly->Layer;
                    result["local_layer"] = world->Local.Collider->Assembly->Layer;
                }
                result["brainSpeed"] = actor->Brain->Speed;
                result["move"] = actor->Brain->Move;
            }
            return result;
        }
        if (action == "defeat" || action == "hurt")
        {
            const auto slot = request.Arguments.value("slot", unsigned(Capacity));
            if (room.Mode != Role::Host || !slot || slot >= Capacity || !service.GetPlacement(slot))
                return { { "ok", false } };
            if (action == "hurt")
            {
                campaign.GetInjuries().Hurt(static_cast<std::uint8_t>(slot), request.Arguments.at("amount").get<float>());
                return { { "ok", campaign.GetInjuries().Injured(static_cast<std::uint8_t>(slot)) } };
            }
            campaign.GetInjuries().Hurt(static_cast<std::uint8_t>(slot), 1200.f);
            return { { "ok", service.GetPlayer(slot)->Down != 0 } };
        }
        if (action == "placement")
        {
            const auto slot = request.Arguments.value("slot", unsigned(Capacity));
            return { { "ok", slot < Capacity && service.Deploy(static_cast<std::uint8_t>(slot), request.Arguments.at("point").get<Vector>(), request.Arguments.value("yaw", 0.f)) } };
        }
        if (action == "stop")
        {
            service.Stop();
            return result;
        }
        if (action == "retry" || action == "continue")
        {
            if (!game || game->MissionState.Phase.Get() != &game->Failed)
                return { { "error", "mission not failed" } };
            if (action == "retry")
                Mission::Restart(GPointer<const char>());
            else
                Mission::Continue(GPointer<const char>());
            return result;
        }
        if (!world || world->LoadState != UnitSlot::Ready)
            return result;

        auto& body = world->Local;
        if (action == "empty-pouch" && room.Mode == Role::Guest)
        {
            // A missing local kit must never create room in the server's inventory.
            const auto held = body.HealthPacks;
            body.HealthPacks = 0;
            return { { "held", held } };
        }
        if (action == "impact")
            return Impact(*world, request.Arguments.at("slot").get<unsigned>(), request.Arguments.at("prop").get<unsigned>(), request.Arguments.at("kind").get<std::string>());
        if (action == "swing")
        {
            // Exercise the guest animation marker without consulting the target roster.
            if (room.Mode != Role::Guest || !body.Carried.Weapon)
                return { { "swing", false } };
            WeaponInstance::Melee(body.Carried.Weapon);
            return { { "swing", true } };
        }
        if (action == "foley")
        {
            result["count"] = cueCount;
            result["time"] = world->Timer.Time;
            result["sounds"] = JSON::array();
            for (auto i = cueCount - std::min(cues.size(), cueCount); i < cueCount; ++i)
            {
                const auto& cue = cues[i % cues.size()];
                result["sounds"].push_back({ i, ResourceKey::Decode(cue.Key), cue.Time, cue.Position, cue.Local, cue.Accepted });
            }
            return result;
        }
        if (action == "weapon_pose")
        {
            const auto rig = body.Rig;
            const auto weapon = body.Carried.Weapon;
            if (!rig || !weapon || !weapon->Primary || !weapon->Primary->Data || !rig->Palette || !rig->Palette->Current)
                return { { "available", false } };
            result["time"] = world->Timer.Time;
            result["step"] = world->Timer.Delta;
            result["state"] = weapon->State;
            result["gun"] = weapon->ID;
            result["action"] = body.FireRequest;
            result["aiming"] = weapon->Aiming;
            result["rounds"] = weapon->Primary->Rounds;
            result["wait"] = weapon->Wait;
            result["interval"] = weapon->Primary->Data->ShotInterval;
            const auto player = rig.As<AnimationController>();
            result["name"] = std::string(player->Name, std::find(player->Name, player->Name + sizeof(player->Name), '\0'));
            result["cursor"] = rig->Palette->Sampled;
            result["frames"] = rig->Palette->Frames;
            result["eye"] = { body.View.Right.Direction, body.View.Up.Direction, body.View.Forward.Direction, body.View.Position.Direction };
            const auto& view = body.WeaponView;
            result["offset"] = { view.Right.Direction, view.Up.Direction, view.Forward.Direction, view.Position.Direction };
            const auto axes = [](const MuzzleTransform& frame) -> JSON
            {
                return { frame.Right, frame.Up, frame.Forward, frame.Position };
            };
            if (rig->Muzzle)
            {
                result["muzzle"] = axes(rig->Muzzle->Local);
                result["world"] = axes(rig->Muzzle->World);
            }
            const auto& pose = *rig->Palette;
            result["count"] = pose.Count;
            if (pose.Count >= 10 && pose.Count < 64)
            {
                result["joints"] = JSON::array();
                for (auto i = 0; i < pose.Count; ++i)
                    result["joints"].push_back(axes(pose.Current[i]));
                if (rig->Bones && rig->Bones->Joints)
                    result["indices"] = std::vector<int>(rig->Bones->Joints.Get(), rig->Bones->Joints.Get() + 25);
            }
            return result;
        }
        if (action == "loose")
        {
            const auto origin = request.Arguments.at("point").get<Vector>();
            const auto velocity = request.Arguments.value("velocity", Vector{});
            const auto variant = request.Arguments.at("variant").get<unsigned>();
            auto& tools = foundry::GetRuntime().GetMissionTools();
            const bool ok = room.Mode == Role::Host && tools.GetLevels().Drop({ 2, variant, origin }, { velocity, {} });
            return { { "ok", ok } };
        }
        if (action == "surface")
        {
            const auto from = request.Arguments.at("from").get<black::Vector3>();
            const auto to = request.Arguments.at("to").get<black::Vector3>();
            campaign::Sightline sight;
            WorldHit block{};
            const bool clear = sight.Clear(*world, from, to, &block);
            JSON contact = { { "clear", clear }, { "point", block.Point }, { "normal", block.Normal }, { "prop", bool(block.Entity) } };
            if (block.Entity)
                for (const auto& slot : world->Slots)
                {
                    if (!slot.Active || slot.State != UnitSlot::Ready)
                        continue;
                    const auto inspect = [&](const UnitProp& object)
                    {
                        if (GPointer<const UnitProp>::Of(&object).GetAddress() == block.Entity.GetAddress())
                        {
                            contact["unit"] = slot.Resident;
                            contact["id"] = object.Placement ? (static_cast<std::uint64_t>(object.Placement->Keys[3]) << 32) | object.Placement->Keys[2] : std::bit_cast<std::uint64_t>(object.Key);
                        }
                    };
                    for (int i = 0; slot.Compact && i < slot.CompactCount; ++i)
                        inspect(slot.Compact[i].Object);
                    for (int i = 0; slot.Compound && i < slot.CompoundCount; ++i)
                        inspect(slot.Compound[i].Object);
                }
            return contact;
        }
        if (action == "inventory")
        {
            const auto& held = body.Carried;
            result["slots"] = JSON::array();
            result["active"] = held.Slot;
            result["transfer"] = campaign.GetItems().Status();
            result["state"] = static_cast<int>(held.State);
            result["busy"] = held.Busy;
            result["ammo"] = held.Ammo;
            result["packs"] = body.HealthPacks;
            result["attachments"] = JSON::array();
            for (unsigned i = 0; held.Suppressors && i < held.SuppressorCount; ++i)
                if (held.Suppressors[i])
                    result["attachments"].push_back(i);
            for (auto slot : held.GetSlots())
                result["slots"].push_back({ slot ? slot->ID : -1, slot && slot->Primary ? slot->Primary->Rounds : 0 });
            result["items"] = JSON::array();
            if (auto manager = *PickupManager::Current)
            {
                const auto capacity = PickupPool::GetCapacity(*manager);
                result["capacity"] = capacity;
                unsigned occupied = 0;
                unsigned dormant = 0;
                const bool motion = request.Arguments.value("motion", false);
                for (std::size_t i = 0; i < capacity; ++i)
                {
                    const auto* entry = PickupPool::Find(*manager, i);
                    if (!entry)
                        continue;
                    ++occupied;
                    const auto& item = *entry;
                    if (!item.Active || item.Removing)
                    {
                        // USA 0x1BED90 retains the slot of a script pickup with bit 3 set.
                        if (!item.Active && !item.Removing && (item.Flags & 8))
                            ++dormant;
                        continue;
                    }
                    if (manager->Nearest.Get() == &item)
                        result["nearest"] = i;
                    result["items"].push_back({ { "index", i }, { "spawn_frame", item.SpawnFrame }, { "key", item.Object.ID() }, { "kind", item.Kind }, { "variant", item.Variant }, { "position", item.Position }, { "up", item.Basis[1].Direction }, { "forward", item.Basis[2].Direction }, { "dynamic", static_cast<bool>(item.Physics) }, { "rounds", item.Rounds } });
                    result["items"].back()["flags"] = item.Flags;
                    if (!motion || !item.Physics)
                        continue;
                    const auto assembly = item.Physics->Assembly;
                    if (!assembly || !assembly->Count || !assembly->Fixtures)
                        continue;
                    const auto rigid = assembly->Fixtures->Body;
                    if (rigid && rigid->World)
                        result["items"].back()["motion"] = { { "step", rigid->World->Step }, { "linear", rigid->Linear }, { "angular", rigid->Angular }, { "rest", rigid->RestCount }, { "limit", rigid->World->RestSteps } };
                }
                result["occupied"] = occupied;
                result["dormant"] = dormant;
            }
            return result;
        }
        if (action == "look")
        {
            const auto yaw = request.Arguments.at("heading").get<float>();
            const auto pitch = request.Arguments.at("pitch").get<float>();
            if (body.Brain.GetAddress() != GPointer<LookController>::Of(&body.Controls).GetAddress() ||
                !(std::abs(yaw) <= std::numbers::pi_v<float> && std::abs(pitch) <= 1.5f))
                return { { "error", "invalid view or inactive controller" } };
            constexpr float Degrees = 180.f / std::numbers::pi_v<float>;
            body.Controls.Yaw = yaw * Degrees;
            body.Controls.Pitch = -pitch * Degrees;
            return { { "adjusted", true } };
        }
        result["transition"] = world->Transition;
        result["stalled"] = game->Stalled;
        result["stall_request"] = game->StallRequest;
        for (const auto& buffer : world->Slots)
            result["units"].push_back({ { "unit", buffer.Resident }, { "state", buffer.State }, { "active", buffer.Active } });
        if (action == "formation")
            return FormationTargets();
        if (action == "threats")
            return Threats(request.Arguments.value("target", std::uint64_t{}));
        if (action == "saturate")
            return Saturate();
        if (action == "rewards")
        {
            result["silver"] = world->SilverWeapons;
            result["bonus"] = world->BonusM16A2;
            result["level"] = world->Level;
            result["stage"] = world->Stage;
            result["unit"] = world->Unit;
            result["difficulty"] = game->Difficulty;
            result["ammo"] = body.Carried.Ammo;
            if (auto weapon = body.Carried.Weapon)
            {
                result["weapon"] = weapon->ID;
                result["secondary"] = weapon->Secondary ? weapon->Secondary->Reserve : 0;
            }
            const auto* database = WeaponDatabase::Get();
            result["settings"] = JSON::array();
            if (database && database->Table && database->Table->Count == 17 && database->Table->Definitions)
                for (unsigned i = 0; i < database->Table->Count; ++i)
                {
                    const auto& definition = database->Table->Definitions[i];
                    if (const auto& optics = definition.Optics)
                        result["settings"].push_back({ definition.Name, optics->MagazineSize, optics->Player.ShotInterval, optics->AI.ShotInterval });
                }
            return result;
        }
        if (action == "victory")
        {
            // Only the final primary sets the clear flag before MissionState::Complete.
            // Calling Complete alone shows the report but records an attempt.
            if (!world->Objectives || world->ObjectiveCount > protocol::Mission::Limit)
                return { { "error", "objectives not ready" } };
            for (auto& row : std::span(world->Objectives.Get(), world->ObjectiveCount))
            {
                if (!row.Definition || !(row.Definition->Flags & 1) || row.State == 3)
                    continue;
                row.State = 1;
                if (row.Definition->Target)
                    row.Progress = row.Definition->Target - 1;
                Objective::Advance(GPointer<Objective>::Of(&row), 0);
                result["id"] = row.Definition->ID();
                return result;
            }
            return { { "error", "no terminal objective" } };
        }
        if (action == "objectives")
        {
            const auto score = *MissionScore::Current;
            const auto manager = *PickupManager::Current;
            if (!score || !score->Values || !manager || !world->Objectives || world->ObjectiveCount > protocol::Mission::Limit)
                return { { "error", "objectives not ready" } };
            result["counts"] = score->Values->Counts;
            result["items"] = JSON::array();
            result["collectibles"] = JSON::array();
            result["rows"] = JSON::array();
            for (std::size_t i = 0, count = PickupPool::GetCapacity(*manager); i < count; ++i)
            {
                const auto* entry = PickupPool::Find(*manager, i);
                if (!entry)
                    continue;
                const auto& item = *entry;
                if (!item.Active || item.Removing)
                    continue;
                result["items"].push_back(item.Object.ID());
                if (item.Kind == 3)
                    result["collectibles"].push_back({ { "key", item.Object.ID() }, { "position", item.Position } });
            }
            for (const auto& row : std::span(world->Objectives.Get(), world->ObjectiveCount))
                if (row.Definition)
                    result["rows"].push_back({ row.Definition->ID(), row.Progress, row.State });
            return result;
        }
        if (action == "areas")
        {
            result["areas"] = JSON::array();
            auto* objects = MissionObjects::Get();
            if (!objects || world->Transition || !AreaTrigger::Methods || !AreaTrigger::Unit)
                return result;
            for (std::size_t list = 0; list < objects->Triggers.size(); ++list)
            {
                const auto areas = objects->Triggers[list];
                for (std::size_t i = 0; areas && i < objects->TriggerCounts[list]; ++i)
                {
                    const auto area = areas[i];
                    if (!area || area->Object.Methods.Get() != AreaTrigger::Methods.Get() || area->Mode != 0)
                        continue;
                    const bool stream = area->Operation != AreaTrigger::Action::Fire;
                    if (!stream && !request.Arguments.value("scripts", false))
                        continue;
                    JSON item = { { "id", area->Object.ID() }, { "current", areas.Get() == world->Slots[world->GetSlot()].Triggers.Get() }, { "operation", static_cast<unsigned>(area->Operation) }, { "armed", area->Armed }, { "unit", stream ? AreaTrigger::Unit(area) : 0 }, { "inverse", area->Inverse }, { "half", area->Half } };
                    for (unsigned j = 0; area->Object.Links && j < area->Object.LinkCount; ++j)
                        if (const auto link = area->Object.Links[j])
                            item["links"].push_back(link->ID());
                    result["areas"].push_back(std::move(item));
                }
            }
            return result;
        }
        if (action == "props" || action == "break")
        {
            const auto target = request.Arguments.value("target", std::uint64_t{});
            const auto selected = request.Arguments.value("part", 255u);
            const auto limit = std::min(128u, request.Arguments.value("limit", 12u));
            result["props"] = JSON::array();
            const auto visit = [&](const UnitProp& item, unsigned part, int state, float health)
            {
                const auto id = item.Placement ? (static_cast<std::uint64_t>(item.Placement->Keys[3]) << 32) | item.Placement->Keys[2] : std::bit_cast<std::uint64_t>(item.Key);
                if ((target && (id != target || (part != selected && selected != 256))) || (!target && request.Arguments.value("compound", false) && part == 255))
                    return false;
                const auto model = item.Model.As<PropModel>();
                if (!id || !model || !model->Parts || !std::isfinite(health) || state >= model->StateCount)
                    return false;
                const bool damageable = state >= 0 && (model->Parts[state].Flags & 3) != 0;
                if (action == "break")
                    return id == target && damageable;
                if (!target && result["props"].size() >= limit)
                    return false;
                if (!target && request.Arguments.contains("near"))
                {
                    const auto point = request.Arguments.at("near").get<black::Vector3>();
                    if (std::hypot(item.Position[0] - point[0], item.Position[1] - point[1], item.Position[2] - point[2]) > request.Arguments.value("radius", 5.f))
                        return false;
                }
                else if (!target && (!damageable || health < 1 || health > 10000))
                    return false;
                result["props"].push_back({ { "id", id }, { "part", part }, { "position", item.Position }, { "health", health }, { "state", state }, { "damageable", damageable }, { "flags", state < 0 ? 0 : model->Parts[state].Flags }, { "next", state < 0 ? -1 : model->Parts[state].Next } });
                auto& sample = result["props"].back();
                sample["active"] = item.Active;
                sample["bound"] = bool(item.Binding);
                sample["static"] = item.Static;
                if (item.Placement)
                    sample["placed"] = item.Placement->Matrix[3];
                if (item.Physics && item.Physics->Assembly)
                {
                    const auto assembly = item.Physics->Assembly;
                    sample["fixtures"] = assembly->Count;
                    if (assembly->Count && assembly->Fixtures && assembly->Fixtures[0].Body)
                    {
                        const auto rigid = assembly->Fixtures[0].Body;
                        sample["body"] = rigid->Position;
                        sample["rotation"] = rigid->Orientation;
                        sample["speed"] = rigid->Linear;
                        sample["angular"] = rigid->Angular;
                        sample["physics"] = rigid->Flags & 7;
                    }
                }
                return false;
            };
            if (world->Transition)
                return result;
            const auto resident = request.Arguments.value("unit", static_cast<int>(world->Unit));
            const auto slot = std::ranges::find(world->Slots, resident, &UnitSlot::Resident);
            if (slot == world->Slots.end() || !slot->Active || slot->State != UnitSlot::Ready)
                return result;
            const auto& unit = *slot;
            for (int i = 0; unit.Compact && i < unit.CompactCount; ++i)
            {
                auto& prop = unit.Compact[i];
                if (visit(prop.Object, 255, prop.State, prop.Health))
                {
                    CompactProp::Damage(GPointer<CompactProp>::Of(&prop), prop.Health + 1);
                    return { { "broken", target } };
                }
            }
            for (int i = 0; unit.Compound && i < unit.CompoundCount; ++i)
            {
                auto& prop = unit.Compound[i];
                for (unsigned part = 0; prop.Parts && part < prop.Count; ++part)
                {
                    const auto& piece = prop.Parts[part];
                    if (visit(prop.Object, part, piece.State, piece.Health))
                    {
                        CompoundProp::Damage(GPointer<CompoundProp>::Of(&prop), part, piece.Health + 1, 0);
                        return { { "broken", target } };
                    }
                }
            }
            return result;
        }
        if (action == "actors" || action == "stance" || action == "shock" || action == "strike" || action == "arm" || action == "report" || action == "enemy-shot")
        {
            const auto target = request.Arguments.value("target", std::uint64_t{});
            result["actors"] = JSON::array();
            const bool targets = request.Arguments.value("targets", false);
            if (targets && World::Get())
                result["local_target"] = World::Get()->Local.TargetID;
            if (auto* pool = CharacterPool::Get())
            {
                const auto* physics = PhysicsSystem::Get();
                const auto* solver = physics ? physics->Active.Get() : nullptr;
                if (solver)
                {
                    result["inline"] = std::ranges::count(physics->Used, 1);
                    result["fixtures"] = solver->FixtureCount;
                    result["limit"] = solver->FixtureCapacity;
                }
                result["capacity"] = pool->Capacity;
                result["count"] = pool->Count;
                if (const auto* ai = AIManager::Get())
                {
                    result["behaviours"] = ai->Count;
                    if (ai->Count <= 64 && ai->Used && ai->Behaviours)
                    {
                        unsigned spare = 0;
                        for (unsigned i = 0; i < ai->Count; ++i)
                            spare += !ai->Used[i] && ai->Behaviours[i];
                        result["spare"] = spare;
                    }
                    unsigned free = 0;
                    for (auto it = ai->Free; it; it = it->NextFree)
                    {
                        if (free >= ai->Brains.size() || !std::ranges::any_of(ai->Brains, [it](const AIBrain& b)
                        {
                            return it.Get() == &b && !b.InUse;
                        }))
                            return { { "error", "invalid mission controller free list" } };
                        ++free;
                    }
                    result["free"] = free;
                }
                for (auto character : pool->Active())
                {
                    if (!character || !character->Brain || !character->Brain->IsRunning() || character->Brain->Remove)
                        continue;
                    const auto& brain = *character->Brain;
                    auto& actor = *character;
                    const auto id = actor.Object.ID();
                    const auto partner = PartnerSlot(actor.Object.Key);
                    if (action == "enemy-shot" && room.Mode == Role::Host && id && id == target && partner == Unassigned && brain.Type >= AIBrain::FirstEnemy && actor.LifeState == Character::Alive)
                    {
                        const auto seat = request.Arguments.value("slot", unsigned(Capacity));
                        if (seat >= Capacity)
                            return { { "fired", false } };
                        const auto* victim = seat ? campaign::Actors::Find(PartnerKey(seat)) : &body;
                        const auto gun = actor.Carried.Weapon;
                        if (!victim || !gun || !gun->Primary || !gun->Primary->Data || !FireMode::Fire)
                            return { { "fired", false } };
                        aimPoint = victim->Position;
                        aimPoint[1] += std::clamp(request.Arguments.value("height", 1.1f), 0.f, 2.f);
                        const float offset = std::clamp(request.Arguments.value("offset", 0.f), -1.f, 1.f);
                        const float x = aimPoint[0] - actor.Position[0];
                        const float z = aimPoint[2] - actor.Position[2];
                        const float scale = offset / std::max(.01f, std::hypot(x, z));
                        aimPoint[0] += scale * z;
                        aimPoint[2] -= scale * x;
                        aimedShot = id;
                        const auto live = std::exchange(character->Brain->LiveFire, request.Arguments.value("live", true));
                        FireMode::Fire(gun->Primary);
                        character->Brain->LiveFire = live;
                        aimedShot = 0;
                        return { { "fired", true }, { "weapon", gun->ID }, { "aim", aimPoint } };
                    }
                    if (action == "stance" && room.Mode == Role::Host && id && id == target && partner == Unassigned && brain.Type >= AIBrain::FirstEnemy && actor.LifeState == Character::Alive)
                    {
                        // The frozen brain skips Think. Let the title animate the stance and resize the body.
                        character->Brain->Crouch = request.Arguments.at("crouch").get<bool>();
                        return { { "requested", id } };
                    }
                    if (action == "arm" && id && id == target && partner == Unassigned)
                    {
                        const auto name = ResourceKey::Encode(request.Arguments.value("weapon", ""));
                        const auto* database = WeaponDatabase::Get();
                        if (database && database->Table && name)
                            for (unsigned i = 0; i < database->Table->Count; ++i)
                                if (const auto* definition = database->Definition(i); definition && definition->Name == *name)
                                    return { { "armed", foundry::GetRuntime().GetMissionTools().GetEnemies().Arm(brain.Index, i) } };
                        return { { "armed", false } };
                    }
                    if (action == "report" && id && id == target)
                    {
                        const auto held = actor.Carried.Weapon;
                        const auto channel = held && held->Primary ? held->Primary->Sound : nullptr;
                        if (!channel || !channel->Claimed || !channel->Definition || !held->Definition || !held->Definition->Optics || !WeaponSound::Fire)
                            return { { "fired", false } };
                        if (request.Arguments.contains("suppressed") && partner == Unassigned)
                            held->Suppressed = request.Arguments.at("suppressed").get<bool>();
                        WeaponSound::Fire(channel, GPointer<const Vector4>::Of(&actor.Position), held->Definition->Optics->Player.ShotInterval);
                        return { { "fired", true } };
                    }
                    if (action == "shock" && id && id == target && partner != Unassigned)
                    {
                        const auto point = GPointer<const Vector4>::Of(&body.Position);
                        const auto radius = std::bit_cast<unsigned>(8.f);
                        const auto side = request.Arguments.value("hostile", false) ? ProjectilePool::Enemy : ProjectilePool::Player;
                        for (float power : { 75.f, 50.f })
                            Character::QueueBlast(brain.Body, 0, 0, power, point, radius, side, 0);
                        return { { "queued", actor.Explosion.Active ? actor.Explosion.Power : 0.f } };
                    }
                    if (action == "strike" && room.Mode == Role::Host && id && id == target && (partner != Unassigned || brain.Type >= AIBrain::FirstEnemy))
                    {
                        Character::Strike(brain.Body, 0, GPointer<CameraAxis>::Of(&body.View.Forward).As<const Vector4>(), 0, GPointer<Character>::Of(&body));
                        return { { "struck", id } };
                    }
                    result["actors"].push_back({ { "key", id }, { "type", brain.Type }, { "health", actor.Health }, { "state", actor.LifeState }, { "position", actor.Position }, { "height", actor.Height }, { "partner", partner }, { "fire", brain.Fire }, { "slot", brain.Index }, { "reload", brain.Reload }, { "melee", brain.Melee }, { "hit", actor.Hit }, { "rate", brain.Rate }, { "kinematic", actor.Kinematic } });
                    if (const auto shield = actor.GetShield(); shield && (shield->ModelCount == 3 || shield->GetModel()))
                    {
                        result["actors"].back()["shield"] = shield->GetModel() ? shield->Selected : -1;
                        result["actors"].back()["shield_damage"] = actor.ShieldDamage;
                    }
                    if (campaign::IsReinforcement(actor.Object.Key))
                    {
                        result["actors"].back()["reinforcement"] = true;
                        if (const auto* objects = MissionObjects::Get())
                            if (const auto source = campaign::Actors::FindSpawn(*objects, actor.Object.Key))
                                result["actors"].back()["source"] = source->Object.ID();
                    }
                    if (solver && solver->Assemblies && actor.Collider && actor.Collider->Owner == character)
                    {
                        const auto assembly = actor.Collider->Assembly;
                        if (assembly && assembly->Index < solver->AssemblyCapacity && solver->Assemblies[assembly->Index] == assembly &&
                            assembly->Count == 1 && assembly->Fixtures && assembly->Fixtures->Body && assembly->Fixtures->Body->World == solver->World)
                            result["actors"].back()["assembly"] = assembly->Index;
                    }
                    if (targets)
                    {
                        auto& sample = result["actors"].back();
                        sample["target_id"] = actor.TargetID;
                        sample["selected"] = brain.Selected;
                        for (const auto& candidate : brain.Targets)
                            sample["targets"].push_back({ candidate.ID, candidate.Visible, candidate.Score, candidate.Distance });
                    }
                    if (actor.Attachments)
                        result["actors"].back()["model"] = actor.Attachments->Weapon.GetAddress();
                    if (actor.Attachments && request.Arguments.value("materials", false))
                    {
                        auto& sample = result["actors"].back();
                        const auto model = actor.Attachments->Weapon.As<const PickupModel>();
                        if (model && model->Meshes && model->Count && model->Count < 32)
                        {
                            sample["details"] = model->Count;
                            sample["material_bytes"] = model->MaterialBytes;
                            if (model->Materials && model->MaterialBytes == sizeof(PickupMaterial) * model->Count)
                                for (unsigned lod = 0; lod < model->Count; ++lod)
                                {
                                    const auto texture = model->Materials[lod].Diffuse;
                                    sample["textures"].push_back({ texture.GetAddress(), texture ? texture->Common : 0u, texture ? texture->Data : 0u, texture ? texture->Format : 0u });
                                }
                        }
                    }
                    if (const auto weapon = actor.Carried.Weapon)
                    {
                        auto& sample = result["actors"].back();
                        sample["weapon"] = weapon->ID;
                        sample["live"] = brain.LiveFire;
                        sample["suppressed"] = weapon->Suppressed != 0;
                        if (weapon->Definition)
                            sample["held"] = ResourceKey::Decode(weapon->Definition->Name);
                        if (weapon->Primary && weapon->Primary->Sound)
                        {
                            sample["claimed"] = weapon->Primary->Sound->Claimed;
                            sample["voice"] = weapon->Primary->Sound->Definition.GetAddress();
                            sample["phase"] = weapon->Primary->Sound->State;
                            const auto sound = weapon->Primary->Sound;
                            const auto gun = foundry::GetRuntime().GetMissionTools().GetWeapons().GetWeapon(sound->Definition.As<const GunVoice>());
                            sample["voice_weapon"] = gun ? ResourceKey::Decode(gun) : "";
                            const auto& calls = playback[sound.GetAddress()];
                            sample["attempted"] = calls.Attempts;
                            sample["audible"] = calls.Accepted;
                            sample["sample"] = calls.Sample ? ResourceKey::Decode(calls.Sample) : "";
                            sample["gain"] = calls.Gain;
                            sample["quiet"] = calls.Quiet;
                            sample["duration"] = calls.Duration;
                        }
                        sample["weapon_state"] = weapon->State;
                        sample["animation"] = partner < Capacity ? gestures[partner].Current : actor.FireRequest;
                        if (partner < Capacity)
                        {
                            sample["gesture"] = gestures[partner].Last;
                            sample["requests"] = gestures[partner].Count;
                        }
                        sample["aim"] = weapon->Aim;
                        if (brain.Index < shots.size() && shots[brain.Index].Owner == id)
                        {
                            sample["pellets"] = shots[brain.Index].Sequence;
                            sample["trajectory"] = shots[brain.Index].Direction;
                        }
                        const auto slot = partner < Capacity ? static_cast<std::size_t>(partner) : Capacity + brain.Index;
                        sample["wait"] = weapon->Wait;
                        if (slot < grips.size() && weapon->Definition && grips[slot].Weapon == weapon->Definition->Name && grips[slot].Owner == id)
                        {
                            const auto& draw = grips[slot];
                            sample["draw"] = draw.Sequence;
                            sample["drawn"] = ResourceKey::Decode(draw.Weapon);
                            sample["grip"] = draw.Distance;
                            sample["posed"] = draw.Modified;
                            if (draw.Detached)
                                sample["magazine"] = draw.Magazine.Position;
                            if (request.Arguments.value("joints", false))
                            {
                                sample["joints"] = JSON::array();
                                for (const auto& bone : draw.Bones)
                                    sample["joints"].push_back({ bone.Right, bone.Up, bone.Forward, bone.Position });
                                sample["equipment"] = JSON::array();
                                for (unsigned i = 0; i < draw.Count; ++i)
                                {
                                    const auto& mount = draw.Equipment[i];
                                    sample["equipment"].push_back({ mount.Right, mount.Up, mount.Forward, mount.Position });
                                }
                                sample["socket"] = { draw.Socket.Right, draw.Socket.Up, draw.Socket.Forward, draw.Socket.Position };
                                sample["basis"] = { actor.Basis[0].Direction, actor.Basis[1].Direction, actor.Basis[2].Direction };
                                if (partner < Capacity)
                                    if (const auto* player = service.GetPlayer(partner))
                                        sample["eye"] = player->View;
                                sample["direction"] = brain.Direction;
                                sample["angles"] = brain.Angles;
                                sample["rate"] = brain.Rate;
                                sample["clock"] = world->Timer.Time;
                                if (actor.Rig)
                                {
                                    const auto& clip = actor.Rig.As<AnimationController>()->Name;
                                    sample["clip"] = std::string(clip, std::find(clip, clip + sizeof(clip), '\0'));
                                }
                            }
                        }
                        if (weapon->Primary)
                            sample["rounds"] = weapon->Primary->Rounds;
                    }
                }
            }
            return result;
        }
        if (action == "down" && body.LifeState == Character::Alive)
        {
            body.Health = 0;
            LookController::Message(GPointer<LookController>::Of(&body.Controls), 5, 0, 0, 0);
        }
        else if (action == "use_pack" && body.LifeState == Character::Alive)
            Character::UseHealthPack(GPointer<Character>::Of(&body), Character::CarriedPack);
        else if (action == "health_pack" && body.LifeState == Character::Alive)
        {
            if (!body.HealthPacks && !Character::TakeHealthPack(GPointer<Character>::Of(&body)))
                return { { "error", "could not take a health pack" } };
        }
        else if (action == "complete")
            GameState::Complete(GPointer<GameState>::Of(&game->MissionState), 0);
        else if (action == "fail")
            GameState::Fail(GPointer<GameState>::Of(&game->MissionState), 0);
        else if (action != "status")
            return { { "error", "invalid operation for the current state" } };

        if (auto pool = *ProjectilePool::Current)
        {
            const auto collect = [&](const auto& items, const auto& active, const auto& sides, bool rocket)
            {
                for (std::size_t i = 0; i < items.size(); ++i)
                {
                    if (!active[i])
                        continue;
                    const auto& shot = items[i];
                    result["projectiles"].push_back({ { "rocket", rocket }, { "side", sides[i] }, { "position", shot.Position }, { "velocity", shot.Velocity }, { "ai", shot.AILaunch }, { "flag", shot.Flag } });
                }
            };
            collect(pool->GrenadePool, pool->Grenades, pool->GrenadeSides, false);
            collect(pool->RocketPool, pool->Rockets, pool->RocketSides, true);
        }
        result["level"] = world->Level;
        result["unit"] = world->Unit;
        result["stage"] = world->Stage;
        result["state"] = body.LifeState;
        result["health"] = body.Health;
        result["health_packs"] = body.HealthPacks;
        if (auto weapon = body.Carried.Weapon; weapon && weapon->Primary)
        {
            result["can_predict"] = service.CanPredictFire(weapon->ID);
            result["confirmed"] = service.EquipmentForPlay() != nullptr;
            result["weapon_state"] = weapon->State;
            result["rounds"] = weapon->Primary->Rounds;
        }
        result["animation"] = body.FireRequest;
        result["suppressed"] = body.Carried.Weapon && body.Carried.Weapon->Suppressed;
        result["kills"] = kills;
        result["explosive_kills"] = blasts;
        result["collision_kills"] = collisions;
        result["player"] = body.Object.ID();
        result["position"] = body.Position;
        result["hud"] = foundry::GetRuntime().GetFeatures().GetInterface().GetHUD().IsPlayerHUDShown();
        result["controller"] = body.Brain ? body.Brain.GetAddress() - GPointer<Character>::Of(&body).GetAddress() : 0;
        result["control"] = body.Brain.GetAddress() == GPointer<LookController>::Of(&body.Controls).GetAddress();
        result["spectating"] = campaign.GetLife().Watching();
        result["zoom"] = body.Carried.Zoom;
        if (const auto* camera = black::Camera::Get())
            result["fov"] = camera->FieldOfView;
        if (campaign.GetLife().Watching() < Capacity)
        {
            const auto& watch = campaign.GetLife().GetSpectator();
            result["shoulder"] = static_cast<unsigned>(watch.Camera().GetMode());
            result["body_visible"] = watch.Camera().ShowsBody();
            result["can_switch"] = watch.CanSwitch();
            if (const auto* camera = black::Camera::Get())
            {
                result["lod_eye"] = camera->Position;
                campaign::Joint basis;
                if (basis.Orient(camera->Orientation))
                    result["lod_gaze"] = basis.Forward;
            }
            if (const auto* display = black::Display::Get())
                if (const auto* frame = display->Camera.GetFrame())
                {
                    result["eye"] = frame->World.Position.Direction;
                    result["gaze"] = frame->World.Forward.Direction;
                }
        }
        result["rescue"] = campaign.GetLife().Progress();
        result["paused"] = game->Paused;
        result["world_time"] = world->Timer.Time;
        result["flags"] = game->MissionState.Flags;
        result["step"] = game->MissionState.Step;
        result["failed"] = game->MissionState.Phase.Get() == &game->Failed;
        result["ending"] = game->MissionState.Phase.Get() == &game->Ending;
        if (*SceneEffects::Current)
            result["filter"] = (*SceneEffects::Current)->ScreenEffect;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
            if (const auto* peer = service.GetPlayer(slot))
                result["players"].push_back({ { "slot", slot }, { "ready", peer->Ready }, { "joining", peer->Joining }, { "down", peer->Down }, { "playing", peer->Playing }, { "stance", peer->Stance }, { "load", peer->Load }, { "unit", peer->Unit }, { "next", peer->NextActive }, { "waiting", peer->Waiting }, { "feet", peer->Feet } });
        return result;
    })
    {
        using Frame = GPointer<const ProjectilePool::Transform>;
        using Velocity = GPointer<const Vector4>;
        hooks.HookFunction(ProjectilePool::FireGrenade, [this](auto& original, GPointer<ProjectilePool> pool, Frame matrix, Velocity velocity, unsigned side)
        {
            if (side < ordnance.size() && matrix && velocity)
            {
                auto& shot = ordnance[side];
                ++shot.Launcher;
                shot.Frame = *matrix;
                shot.Velocity = *velocity;
                shot.Effect = 0;
            }
            original(pool, matrix, velocity, side);
        });
        hooks.HookFunction(ProjectilePool::ThrowGrenade, [this](auto& original, GPointer<ProjectilePool> pool, Frame matrix, Velocity velocity, unsigned side, unsigned flag)
        {
            if (side < ordnance.size() && matrix && velocity)
            {
                auto& shot = ordnance[side];
                ++shot.Hand;
                shot.Frame = *matrix;
                shot.Velocity = *velocity;
                shot.Effect = flag;
            }
            original(pool, matrix, velocity, side, flag);
        });
        hooks.HookFunction(ProjectilePool::FireRocket, [this](auto& original, GPointer<ProjectilePool> pool, unsigned side, Frame matrix, Velocity velocity, std::uint64_t trail)
        {
            if (side < ordnance.size() && matrix && velocity)
            {
                auto& shot = ordnance[side];
                ++shot.Rockets;
                shot.Frame = *matrix;
                shot.Velocity = *velocity;
                shot.Effect = trail;
            }
            original(pool, side, matrix, velocity, trail);
        });
        // Read ownership before the title releases the slot. Another side can
        // launch and detonate while the first grenade is still in flight.
        const auto recordImpact = [this](const auto& slots, const auto& sides, const Projectile& shot)
        {
            for (std::size_t i = 0; i < slots.size(); ++i)
            {
                if (&slots[i] != &shot || sides[i] >= ordnance.size())
                    continue;
                lastImpact = sides[i];
                auto& sample = ordnance[lastImpact];
                ++sample.Detonated;
                sample.Impact = shot.Position;
                break;
            }
        };
        hooks.HookFunction(ProjectilePool::RemoveRocket, [recordImpact](auto& original, GPointer<ProjectilePool> pool, GPointer<Projectile> rocket, unsigned detonate, unsigned effect)
        {
            if (pool && rocket && detonate)
                recordImpact(pool->RocketPool, pool->RocketSides, *rocket);
            original(pool, rocket, detonate, effect);
        });
        hooks.HookFunction(ProjectilePool::DetonateGrenade, [recordImpact](auto& original, GPointer<ProjectilePool> pool, GPointer<Projectile> grenade)
        {
            if (pool && grenade)
                recordImpact(pool->GrenadePool, pool->GrenadeSides, *grenade);
            original(pool, grenade);
        });
        hooks.HookFunction(BulletPool::Spawn, [this](auto& original, GPointer<const Vector4> point, GPointer<BulletPool> pool, GPointer<FireMode> gun, GPointer<const Vector4> direction, float range, float speed, std::uint32_t flags)
        {
            const auto actor = gun && gun->Weapon ? gun->Weapon->Owner : nullptr;
            const auto slot = actor ? PartnerSlot(actor->Object.Key) : Unassigned;
            if (slot >= Capacity || !point || !direction || !pool)
                return original(point, pool, gun, direction, range, speed, flags);
            const auto free = std::ranges::find(pool->Shots, 0, &Bullet::Live);
            BulletSample next{ bullets[slot].Sequence + 1, *point, *direction };
            if (!original(point, pool, gun, direction, range, speed, flags))
                return false;
            if (free != pool->Shots.end())
                next.Reach = free->Reach;
            bullets[slot] = next;
            return true;
        });
        // Observe native deaths separately from the guest's score counter.
        // A swing can reach an unrelated patrolman before the intended target.
        hooks.HookFunction(Character::Die, [this, &service](auto& original, std::uint32_t noise, GPointer<void> manager, GPointer<Character> victim, std::uint32_t part, GPointer<const Vector4> direction, float power, GPointer<Character> shooter)
        {
            if (watching && service.GetRoom().Mode == Role::Host && shooter && victim && victim->Brain && victim->Object.ID() && !IsPartner(victim->Object.Key))
            {
                const auto seat = PartnerSlot(shooter->Object.Key);
                if (seat != Unassigned)
                    casualties[casualtyCount++ % casualties.size()] = { victim->Object.ID(), seat };
            }
            original(noise, manager, victim, part, direction, power, shooter);
        });
        hooks.HookFunction(MissionScore::RecordKill, [this](auto& original, GPointer<MissionScore> score)
        {
            ++kills;
            if (score && (score->KillFlags & 2))
                ++collisions;
            if (score && (score->KillFlags & 4))
                ++blasts;
            original(score);
        });
        // Count the actual local presentation calls, downstream of the server's remote treatment.
        constexpr std::array<foundry::game::CodeSite, 6> KitEffects = { {
            { { 0x001EA7A8 }, "E8 ? ? ? ? 5F 5E 83 C4 08 C2 04 00 8B CF E8" },
            { { 0x001EA835 }, "E8 ? ? ? ? A1 ? ? ? ? 6A 00 6A 00 05 C9" },
            { { 0x001EA84D }, "E8 ? ? ? ? 8A 97 E1 08 00 00 8B 35" },
            { { 0x001EA882 }, "E8 ? ? ? ? 83 C4 1C 5F 5E 83 C4 08 C2 04 00" },
            { { 0x001EA6C4 }, "E8 ? ? ? ? 32 C0 5E C3 8B 35" },
            { { 0x001EA6E5 }, "E8 ? ? ? ? 50 6A 01 6A 00 68" },
        } };
        if (foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "kit presentation", KitEffects))
        {
            for (std::size_t i = 0; i < KitEffects.size(); ++i)
                hooks.HookInstruction(KitEffects[i].Address, [this, i](bjit::hook::InstructionContext&)
                {
                    ++kitEffects[i];
                });
        }

        // Lose one selection after native action dispatch, before the
        // sidestep indexes the target table. Leave acquisition to the AI.
        constexpr foundry::game::CodeSite Step[] = {
            { { 0x001A403E }, "8B 77 04 8B 86 80 02 00 00 8D 8E 60 01 00 00 8D 04 40 C1 E0 05" },
            { { 0x001A40CC }, "8B 83 50 08 00 00 85 C0 74 22 83 F8 08 74 1D" }
        };
        if (foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "sidestep interruption", Step))
        {
            hooks.HookInstruction(Step[0].Address, [this](bjit::hook::InstructionContext& cpu)
            {
                if (!interrupt)
                    return;
                const GPointer<const GPointer<AIBrain>> state(cpu.GetRegister(bjit::guest::Register::EDI));
                const auto brain = state[1];
                if (!brain || !brain->Body || brain->Type < AIBrain::FirstEnemy || brain->Selected < 0)
                    return;
                interrupted = brain->Body->Object.ID();
                if (interrupted)
                {
                    interrupt = false;
                    brain->Selected = -1;
                }
            });
            hooks.HookInstruction(Step[1].Address, [this](bjit::hook::InstructionContext& cpu)
            {
                if (!interrupted || continued)
                    return;
                const GPointer<const AIBrain> brain(cpu.GetRegister(bjit::guest::Register::EBX));
                continued = brain->Body && brain->Body->Object.ID() == interrupted && brain->Selected == -1;
            });
        }
        // FireMode::Fire uses an instant trace for AI and the travelling
        // bullet pool for players. Here EBX still owns the mode and the
        // direction at ESP+0x40 already includes the pellet's spread.
        constexpr foundry::game::CodeSite Trace[] = { { { 0x001DC00D }, "F3 0F 10 44 24 1C 0F 28 4C 24 40 0F 28 5C 24 30" } };
        if (foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "shot direction", Trace))
            hooks.HookInstruction(Trace[0].Address, [this](bjit::hook::InstructionContext& cpu)
            {
                using bjit::guest::Register;
                const GPointer<const FireMode> gun(cpu.GetRegister(Register::EBX));
                const auto body = gun && gun->Weapon ? gun->Weapon->Owner : nullptr;
                if (body && body->Type != Character::Player && body->Brain && body->Brain->Index < shots.size())
                {
                    const GPointer<ShotTrace> trace(cpu.GetRegister(Register::ESP));
                    if (aimedShot && body->Object.ID() == aimedShot)
                    {
                        const float x = aimPoint[0] - trace->Origin[0];
                        const float y = aimPoint[1] - trace->Origin[1];
                        const float z = aimPoint[2] - trace->Origin[2];
                        const float distance = std::hypot(x, y, z);
                        if (distance > .01f)
                            trace->Direction = { x / distance, y / distance, z / distance, 0.f };
                    }
                    auto& shot = shots[body->Brain->Index];
                    shot.Owner = body->Object.ID();
                    ++shot.Sequence;
                    shot.Direction = trace->Direction;
                }
            });
        hooks.HookFunction(Character::Submit, [this](auto& original, GPointer<Character> body, std::uint32_t flags)
        {
            if (!body)
                return original(body, flags);
            std::size_t slot = PartnerSlot(body->Object.Key);
            if (slot >= Capacity && body->Brain)
                slot = Capacity + body->Brain->Index;
            if (slot < grips.size() && body->Carried.Weapon && body->Carried.Weapon->Definition && body->Rig && body->Rig->Bones && body->Rig->Palette)
            {
                const auto& pose = *body->Rig->Palette;
                const auto joints = body->Rig->Bones->Joints;
                const auto valid = [&](unsigned index)
                {
                    return joints[index] >= 0 && joints[index] < pose.Count;
                };
                if (pose.Count == WeaponBones::SoldierJoints && pose.Current && pose.First && joints && valid(WeaponBones::LeftWrist) && valid(WeaponBones::RightWrist))
                {
                    const auto& left = pose.Current[joints[WeaponBones::LeftWrist]].Position;
                    const auto& right = pose.Current[joints[WeaponBones::RightWrist]].Position;
                    auto& draw = grips[slot];
                    draw.Owner = body->Object.ID();
                    ++draw.Sequence;
                    draw.Weapon = body->Carried.Weapon->Definition->Name;
                    draw.Distance = std::hypot(left[0] - right[0], left[1] - right[1], left[2] - right[2]);
                    draw.Modified = !pose.GetBuffer();
                    draw.Detached = false;
                    draw.Count = 0;
                    const auto model = body->Attachments ? body->Attachments->Weapon.As<const black::PickupModel>() : nullptr;
                    if (model && model->Meshes && model->Count)
                        for (const auto& accessory : body->Accessories)
                        {
                            if (!accessory || !accessory->Frame || !accessory->Weapon)
                                continue;
                            const auto mesh = accessory->Weapon.As<const black::PickupModel>();
                            if (mesh->Meshes && mesh->Count && mesh->Meshes->Data == model->Meshes->Data && mesh->Meshes->Draws != model->Meshes->Draws)
                            {
                                draw.Magazine = accessory->Frame->World;
                                draw.Detached = true;
                                continue;
                            }
                            draw.Equipment[draw.Count++] = accessory->Frame->Local;
                        }
                    for (unsigned i = 0; i < draw.Bones.size(); ++i)
                        if (valid(i))
                            draw.Bones[i] = pose.Current[joints[i]];
                    if (body->Rig->Weapon)
                        draw.Socket = body->Rig->Weapon->World;
                }
            }
            original(body, flags);
        });
        hooks.HookFunction(WeaponRig::Request, [this](auto& original, GPointer<WeaponRig> rig, GPointer<AnimationRequest> request)
        {
            const auto* pool = CharacterPool::Get();
            if (pool && rig && request)
            {
                for (auto actor : pool->Active())
                {
                    if (!actor || actor->Rig != rig || &actor->FireRequest != &request->Kind)
                        continue;
                    const auto slot = PartnerSlot(actor->Object.Key);
                    if (slot < Capacity)
                    {
                        auto& gesture = gestures[slot];
                        gesture.Current = request->Kind;
                        if (request->Kind)
                        {
                            gesture.Last = request->Kind;
                            ++gesture.Count;
                        }
                    }
                    break;
                }
            }
            original(rig, request);
        });
        hooks.HookFunction(FireEffects::Emit, [this](auto& original, GPointer<FireEffects> queue, std::uint64_t key, GPointer<const EffectSource> source, std::uint32_t mode, std::uint32_t locator)
        {
            const auto count = queue->Count;
            original(queue, key, source, mode, locator);
            if (mode == 1 && locator == FireEffects::Weapon && source && queue->Count > count && IsPartner(source.As<const Character>()->Object.Key))
                ++flashes;
        });
        hooks.HookFunction(Tracers::Add, [this](auto& original, GPointer<Tracers> pool, std::uint32_t always, GPointer<const Vector4> from, GPointer<const Vector4> to)
        {
            const auto before = pool->Lifetime;
            original(pool, always, from, to);
            if (pool->Lifetime != before)
                ++tracers;
        });
        hooks.HookFunction(SoundQueue::Submit, [this](auto& original, GPointer<SoundQueue> queue, GPointer<SoundTicket> ticket, GPointer<const PlayRequest> request) -> GPointer<SoundTicket>
        {
            const GPointer<SoundTicket> result = original(queue, ticket, request);
            const auto* world = World::Get();
            if (world && request && request->Group == PlayRequest::WorldFoleyGroup && request->Sample && request->Sample->Data)
            {
                const auto& point = request->Position;
                const bool accepted = result && result->Entry && request->Gain > 0 && request->Level > 0 &&
                                      (request->Sample->Data->Flags & Wave::Positional) && request->Sample->Data->Format.Size;
                cues[cueCount++ % cues.size()] = { request->Sample->Key, world->Timer.Time, { point[0], point[1], point[2] }, false, accepted };
            }
            return result;
        });
        hooks.HookFunction(SoundDictionary::Search, [this](auto& original, GPointer<SoundDictionary> dictionary, GPointer<const std::uint64_t> key, std::uint32_t random) -> GPointer<SoundSample>
        {
            // USA 0x14D636 is the return from the view weapon's own sample lookup.
            const auto site = original.GetFrame().GetReturnAddress();
            const GPointer<SoundSample> sample = original(dictionary, key, random);
            const auto* world = World::Get();
            if (world && key && site == 0x14D636)
                cues[cueCount++ % cues.size()] = { *key, world->Timer.Time, {}, true, sample && sample->Data };
            return sample;
        });
        // After the positional Play call, ESP points at the saved WeaponSound
        // from ESI. The request is still on the stack at ESP+0x20 (0x14AFD5).
        constexpr foundry::game::CodeSite Played[] = { { { 0x0014B05B }, "5E 8B E5 5D C2 0C 00" } };
        if (foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "positional shot results", Played))
            hooks.HookInstruction(Played[0].Address, [this](bjit::hook::InstructionContext& cpu)
            {
                using bjit::guest::Register;
                const GPointer<const WeaponPlaybackFrame> frame(cpu.GetRegister(Register::ESP));
                auto& calls = playback[frame->Voice.GetAddress()];
                ++calls.Attempts;
                const auto* request = &frame->Request;
                calls.Gain = request->Gain;
                if ((cpu.GetRegister(Register::EAX) & 255u) && request->Sample && request->Sample->Data && request->Gain > 0.f)
                {
                    calls.Sample = request->Sample->Key;
                    calls.Quiet = (cpu.GetRegister(Register::EBX) & 0xffu) != 0;
                    const auto wave = request->Sample->Data;
                    auto pcm = wave->GetSamples();
                    while (!pcm.empty() && !pcm.back())
                        pcm = pcm.first(pcm.size() - 1);
                    calls.Duration = wave->Format.Rate ? static_cast<float>(pcm.size()) / static_cast<float>(wave->Format.Rate) : 0.f;
                    ++calls.Accepted;
                }
            });
        hooks.HookFunction(WeaponSound::Fire, [this](auto& original, GPointer<WeaponSound> sound, GPointer<const Vector4> origin, float interval)
        {
            original(sound, origin, interval);
            const auto* pool = CharacterPool::Get();
            if (!pool || !sound || !sound->Claimed || !sound->Definition)
                return;
            for (auto actor : pool->Active())
            {
                if (!actor || !actor->Brain || !actor->Brain->IsRunning() || !IsPartner(actor->Object.Key))
                    continue;
                auto gun = actor->Carried.Weapon;
                if (gun && gun->Primary && gun->Primary->Sound == sound)
                {
                    ++sounds;
                    break;
                }
            }
        });
        hooks.HookFunction(AIManager::ReportShot, [this](auto& original, std::uint32_t noise, GPointer<AIManager> manager, GPointer<const Vector4> origin, GPointer<Character> shooter)
        {
            original(noise, manager, origin, shooter);
            if (shooter && IsPartner(shooter->Object.Key) && noise != 11)
                ++noises;
        });
    }
}
