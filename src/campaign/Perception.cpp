#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/EnemyFocus.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/AI.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <utility>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// The sidestep action clears the trigger, then computes a direction
        /// relative to its target. EAX is the observer and EDI is the action.
        constexpr foundry::game::CodeSite BeginStep = { { 0x001B0B2E }, "8B 5F 04 8B 83 80 02 00 00 8D 8B 60 01 00 00 8D 04 40 C1 E0 05" };
        /// The same failure path as two blocked directions. Ends the action
        /// through BLACK's own state machine with a negative result.
        constexpr foundry::game::CodeSite Blocked = { { 0x001B0CC7 }, "6A 00 8B C7 E8 ? ? ? ? 5F 5E 5B 8B E5 5D C3" };
        /// USA 0x1497A assigns the action at brain + 0x1A60. Its update
        /// indexes the target list even after the selected slot becomes -1.
        constexpr foundry::game::CodeSite FaceTarget = { { 0x001A4041 }, "8B 86 80 02 00 00 8D 8E 60 01 00 00 8D 04 40 C1 E0 05 03 C1 8B 00 8B 0D ? ? ? ? 8D 04 40" };
        /// The action keeps its movement and timeout when facing is unavailable.
        constexpr foundry::game::CodeSite FinishStep = { { 0x001A40C9 }, "8B 5F 04 8B 83 50 08 00 00 85 C0 74 22 83 F8 08 74 1D" };

        /// @param brain Observer entering or updating a movement action.
        /// @return Whether the current record still names a target.
        bool HasTarget(const AIBrain& brain) noexcept
        {
            const auto slot = static_cast<std::size_t>(brain.Selected);
            return slot < brain.Targets.size() && brain.Targets[slot].ID >= 0;
        }

        /// USA 0x1AD5BB returns sight and range tests for EBX. Only a visible
        /// candidate reaches the comparison against the nearest at 0x1AD5C8.
        constexpr foundry::game::CodeSite Visible = { { 0x001AD5C8 }, "F3 0F 10 47 08 0F 2F C4 76 08 F3 0F 11 67 08 89 5F 04" };

        /// Remember calls this at USA 0x1A7B2B to save the actual target and
        /// observer positions. The recent sight term at 0x193DD5 requires it.
        constexpr foundry::game::CodeSite Locate = { { 0x0018BA50 }, "55 8B EC 8B 06 8B 0D ? ? ? ? 8D 04 40 83 E4 F0 8D 84 81 AC 0F 00 00 C6 46 05 01 E8 ? ? ? ? 0F 28 00 8B 55 08 0F 29 46 20" };
        /// BLACK passes the candidate in ESI and its observer's table on the stack.
        using LocateTarget = foundry::GFunction<void(foundry::InRegister<bjit::guest::Register::ESI, GPointer<TargetRecord>>, GPointer<std::array<TargetRecord, 3>>)>;

        /// Restore the campaign list even when a title call ends the current frame.
        struct RestoreSquad
        {
            AIManager& Manager;               ///< Active mission.
            decltype(AIManager::Squad) Saved; ///< Unmodified list owned by BLACK.

            /// Restore the original four entries.
            ~RestoreSquad()
            {
                Manager.Squad = Saved;
            }
        };

        /// @param targets Candidate table owned by one of BLACK's native controllers.
        /// @return The soldier comparing those candidates, if still alive.
        const AIBrain* Observer(const std::array<TargetRecord, 3>& targets)
        {
            const auto* manager = AIManager::Get();
            if (manager)
                for (const auto& brain : manager->Brains)
                    if (&brain.Targets == &targets && brain.IsRunning() && !brain.Remove && brain.Body && brain.Body->LifeState == Character::Alive)
                        return &brain;
            return nullptr;
        }
    }

    /// Only the soldier who actually saw a candidate may use that visibility
    /// during admission. A nested title call must not inherit another scan.
    struct Actors::Sightings
    {
        Sightings*& Current;    ///< Active scan of the owning Actors instance.
        Sightings* Previous;    ///< Enclosing scan, if any.
        std::uint32_t Address;  ///< Guest address of the perception data in EDI.
        const AIBrain* Brain;   ///< Observer who owns the target table.
        std::uint32_t Seen = 0; ///< Live target IDs that passed BLACK's complete visibility test.

        /// @param current Scan binding for synchronous calls into the title.
        /// @param senses Perception data supplied by BLACK.
        Sightings(Sightings*& current, GPointer<GPointer<AIBrain>> senses) noexcept :
            Current(current),
            Previous(std::exchange(current, this)),
            Address(senses.GetAddress()),
            Brain((*senses).Get())
        {
        }

        /// Restore the previous binding even when the title exits the pass early.
        ~Sightings()
        {
            Current = Previous;
        }

        /// @param observer Brain comparing a new candidate with its existing targets.
        /// @param id Target ID of the candidate.
        /// @return Whether this comparison follows an actual sighting of that player.
        bool Saw(const AIBrain* observer, std::int32_t id) const noexcept
        {
            return observer == Brain && static_cast<unsigned>(id) < 32 && (Seen & (1u << id));
        }
    };

    const Character* Actors::TargetPlayer(std::int32_t id, const World& world, const Room& room) const noexcept
    {
        if (id < 0)
            return nullptr;
        if (world.Local.TargetID == id)
            return !room.IsDedicatedServer() && world.Local.LifeState == Character::Alive ? &world.Local : nullptr;
        if (const auto* pool = CharacterPool::Get())
            for (auto body : pool->Active())
            {
                if (!body || body->TargetID != id || body->LifeState != Character::Alive)
                    continue;
                const auto slot = PartnerSlot(body->Object.Key);
                if (slot < Capacity && (room.Members & (1u << slot)) && partners[slot].Body == body &&
                    partners[slot].Participant == network.GetParticipant(slot) && body->Brain && body->Brain->IsRunning() && !body->Brain->Remove)
                    return body.Get();
            }
        return nullptr;
    }

    void Actors::RememberPlayers(AIBrain& brain, std::uint32_t visible, const Room& room) const
    {
        const auto* world = World::Get();
        if (!world)
            return;
        while (visible)
        {
            const auto id = std::countr_zero(visible);
            visible &= visible - 1;
            if (std::ranges::contains(brain.Targets, id, &TargetRecord::ID) || !TargetPlayer(id, *world, room))
                continue;
            // Let the current behaviour decide whether to admit this sighting.
            // Remember protects the selected record and replaces only a weaker one.
            AIBrain::Remember(GPointer<decltype(brain.Targets)>::Of(&brain.Targets), id, 1);
        }
    }

    bool Actors::InstallPerception(foundry::HookGroup& hooks)
    {
        const foundry::game::CodeSearch code(*foundry::GetRunner().Machine);
        if (!foundry::game::Present(code, "soldier sidestep", std::array{ BeginStep, Blocked, FaceTarget, FinishStep }))
            return false;
        hooks.HookInstruction(BeginStep.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (active && !HasTarget(*GPointer<const AIBrain>(cpu.GetRegister(bjit::guest::Register::EAX))))
                cpu.ContinueAt(Blocked.Address);
        });
        hooks.HookInstruction(FaceTarget.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (active && !HasTarget(*GPointer<const AIBrain>(cpu.GetRegister(bjit::guest::Register::ESI))))
                cpu.ContinueAt(FinishStep.Address);
        });
        if (AIBrain::Remember)
            hooks.HookFunction(AIBrain::Remember, [this](auto& original, GPointer<std::array<TargetRecord, 3>> targets, std::int32_t id, std::uint32_t update)
            {
                // Scripted alerts and sounds can bypass the visual candidate list.
                // BLACK uses a negative result when a target cannot be admitted.
                if (active && id >= 0 && network.GetRoom().IsDedicatedServer())
                    if (const auto* world = World::Get(); world && id == world->Local.TargetID)
                        return std::int32_t(-1);
                return original(targets, id, update);
            });
        if (AIBrain::Remember && AIBrain::Perceive &&
            foundry::game::Present(code, "squad sightings", std::array{ Visible, Locate }))
            hooks.HookInstruction(Visible.Address, [this](bjit::hook::InstructionContext& cpu)
            {
                if (!scan || cpu.GetRegister(bjit::guest::Register::EDI) != scan->Address)
                    return;
                const GPointer<Character> body(cpu.GetRegister(bjit::guest::Register::EBX));
                if (body && static_cast<unsigned>(body->TargetID) < 32)
                    scan->Seen |= 1u << body->TargetID;
            });
        if (AIBrain::Perceive)
            hooks.HookFunction(AIBrain::Perceive, [this](auto& original, GPointer<GPointer<AIBrain>> senses)
            {
                if (!active || !senses || !*senses)
                    return original(senses);
                const auto room = network.GetRoom();
                auto* ai = room.Mode == Role::Host && (room.HasGuests() || room.IsDedicatedServer()) ? AIManager::Get() : nullptr;
                if (!ai || !(*senses)->Body || !IsEnemy(*(*senses)->Body))
                    return original(senses);
                // The native pass ORs the tested IDs into the same mask and
                // keeps the nearest visible target across batches (USA 0x1AD554,
                // 0x1AD5CD). A nearer teammate may be behind a wall.
                Sightings observations(scan, senses);
                {
                    const RestoreSquad originalSquad{ *ai, ai->Squad };
                    if (room.IsDedicatedServer())
                        if (const auto* world = World::Get())
                            for (auto& member : ai->Squad)
                                if (member.Get() == &world->Local)
                                    member = {};
                    auto entry = ai->Squad.begin();
                    for (std::uint8_t slot = 1; slot < Capacity; ++slot)
                    {
                        const auto actor = partners[slot].Body;
                        if (!actor || !(room.Members & (1u << slot)) || partners[slot].Participant != network.GetParticipant(slot) ||
                            !Partner(slot) || std::ranges::contains(originalSquad.Saved, actor))
                            continue;
                        while (entry != ai->Squad.end() && *entry)
                            ++entry;
                        if (entry == ai->Squad.end())
                        {
                            original(senses);
                            ai->Squad = {};
                            entry = ai->Squad.begin();
                        }
                        *entry++ = actor;
                    }
                    original(senses);
                }
                if (observations.Seen && (*senses).Get() == observations.Brain && room.HasGuests())
                    RememberPlayers(**senses, observations.Seen, room);
            });
        if (TargetRecord::ScoreTargets)
            hooks.HookFunction(TargetRecord::ScoreTargets, [this](auto& original, GPointer<TargetRecord> candidate, GPointer<std::array<TargetRecord, 3>> targets)
            {
                if (!active || !candidate || !targets || candidate->ID < 0)
                    return original(candidate, targets);
                const auto room = network.GetRoom();
                if (room.Mode != Role::Host || !room.HasGuests())
                    return original(candidate, targets);
                const auto* observer = Observer(*targets);
                const auto* world = World::Get();
                if (!observer || !IsEnemy(*observer->Body) || !world)
                    return original(candidate, targets);
                const auto* player = TargetPlayer(candidate->ID, *world, room);
                if (!player)
                    return original(candidate, targets);

                // Remember scores an uninitialized distance and time (USA
                // 0x1A79C9 and 0x1A7A09) before the first update. Apply the
                // current observation only to that temporary admission record.
                if (candidate->Distance == 100000.f && candidate->LastRelevant < 0.f &&
                    !std::ranges::contains(*targets, candidate->ID, &TargetRecord::ID))
                {
                    const auto& a = observer->Body->Position;
                    const auto& b = player->Position;
                    candidate->Distance = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
                    candidate->LastRelevant = world->Timer.Time;
                    // A fourth human competes against three updated records.
                    // Carry over the sighting for this pass only. Sound and
                    // script admissions still begin without line of sight.
                    if (scan && scan->Saw(observer, candidate->ID))
                    {
                        const LocateTarget locate(Locate.Address);
                        locate(candidate, targets);
                        candidate->Visible = 1;
                        candidate->LastSeen = world->Timer.Time;
                    }
                }
                original(candidate, targets);

                const auto selected = static_cast<std::size_t>(observer->Selected);
                const bool current = selected < targets->size() && (*targets)[selected].ID == candidate->ID;
                const bool challenged = current && std::ranges::any_of(*targets, [&](const TargetRecord& other)
                {
                    return other.Visible && other.ID != candidate->ID && TargetPlayer(other.ID, *world, room);
                });
                const EnemyFocus focus{ observer->Type, player != &world->Local, challenged };
                candidate->Score = focus.Score(candidate->Score);
            });
        return true;
    }
}
