#include <multiplayer/campaign/Actors.hpp>

#include <foundry/black/AI.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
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
        const Character* Observer(const std::array<TargetRecord, 3>& targets)
        {
            const auto* manager = AIManager::Get();
            if (manager)
                for (const auto& brain : manager->Brains)
                    if (&brain.Targets == &targets && brain.IsRunning() && !brain.Remove && brain.Body && brain.Body->LifeState == Character::Alive)
                        return brain.Body.Get();
            return nullptr;
        }
    }

    void Actors::InstallPerception(foundry::HookGroup& hooks)
    {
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
        if (AIBrain::Perceive)
            hooks.HookFunction(AIBrain::Perceive, [this](auto& original, GPointer<GPointer<AIBrain>> senses)
            {
                auto* ai = active && network.GetRoom().Mode == Role::Host ? AIManager::Get() : nullptr;
                if (!ai || !senses || !*senses || !(*senses)->Body || !IsEnemy(*(*senses)->Body))
                    return original(senses);
                // The native pass ORs the tested IDs into the same mask and
                // keeps the nearest visible target across batches (USA 0x1AD554,
                // 0x1AD5CD). A nearer teammate may be behind a wall.
                const RestoreSquad originalSquad{ *ai, ai->Squad };
                if (network.GetRoom().IsDedicatedServer())
                    if (const auto* world = World::Get())
                        for (auto& member : ai->Squad)
                            if (member.Get() == &world->Local)
                                member = {};
                auto entry = ai->Squad.begin();
                for (std::uint8_t slot = 1; slot < Capacity; ++slot)
                {
                    const auto actor = partners[slot].Body;
                    if (!actor || !Partner(slot) || std::ranges::contains(originalSquad.Saved, actor))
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
            });
        if (TargetRecord::ScoreTargets)
            hooks.HookFunction(TargetRecord::ScoreTargets, [this](auto& original, GPointer<TargetRecord> candidate, GPointer<std::array<TargetRecord, 3>> targets)
            {
                // Remember scores an uninitialized distance and time (USA
                // 0x1A79C9 and 0x1A7A09) before the first update. Apply the
                // current observation only to that temporary admission record.
                if (!active || !candidate || !targets || candidate->ID < 0 || candidate->Distance != 100000.f || candidate->LastRelevant >= 0.f ||
                    std::ranges::contains(*targets, candidate->ID, &TargetRecord::ID))
                    return original(candidate, targets);
                const auto room = network.GetRoom();
                if (room.Mode != Role::Host || !(room.Members & ~1u))
                    return original(candidate, targets);
                const auto* observer = Observer(*targets);
                const auto* world = World::Get();
                if (!observer || !IsEnemy(*observer) || !world)
                    return original(candidate, targets);
                const Character* player = world->Local.TargetID == candidate->ID ? &world->Local : nullptr;
                for (std::uint8_t slot = 1; !player && slot < Capacity; ++slot)
                    if (const auto* partner = Partner(slot); partner && partner->TargetID == candidate->ID)
                        player = partner;
                if (player && player->LifeState == Character::Alive)
                {
                    const auto& a = observer->Position;
                    const auto& b = player->Position;
                    candidate->Distance = std::hypot(a[0] - b[0], a[1] - b[1], a[2] - b[2]);
                    candidate->LastRelevant = world->Timer.Time;
                }
                original(candidate, targets);
            });
    }
}
