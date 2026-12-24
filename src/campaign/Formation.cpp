#include <multiplayer/campaign/Actors.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/AI.hpp>
#include <foundry/black/Game.hpp>

#include <bjit/guest/Machine.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::campaign
{
    using black::AIBrain;
    using black::AIManager;
    using black::Character;
    using black::FormationMember;
    using black::Vector4;
    using foundry::GPointer;

    namespace
    {
        /// @param manager Live brains in the current mission.
        /// @param local The player, outside the AI character pool.
        /// @param actor A possibly expired reference from a previous group arrangement.
        /// @return Whether an active controller still owns this body.
        bool IsLive(const AIManager& manager, const Character& local, GPointer<Character> actor)
        {
            if (!actor)
                return false;
            if (actor.Get() == &local)
                return local.LifeState == Character::Alive;
            const auto brain = std::ranges::find(manager.Brains, actor, &AIBrain::Body);
            return brain != manager.Brains.end() && brain->IsRunning() && !brain->Remove && actor->LifeState == Character::Alive;
        }

        /// Redirects one calculation to the current leader without retaining a replacement anchor.
        struct LeaderScope
        {
            FormationMember& Member;   ///< Caller-owned assignment.
            GPointer<Character> Saved; ///< Original reference, including null.

            /// Restores the native assignment when the call returns or unwinds.
            ~LeaderScope()
            {
                Member.Anchor = Saved;
            }
        };
    }

    bool Actors::InstallFormation(foundry::HookGroup& hooks)
    {
        if (!FormationMember::Destination)
            return false;
        hooks.HookFunction(FormationMember::Destination, [this](auto& original, GPointer<FormationMember> member, GPointer<Vector4> destination)
        {
            if (!active)
                return original(member, destination);
            if (!destination)
                return destination;
            const auto* manager = AIManager::Get();
            const auto* world = black::World::Get();
            if (!member || !manager || !world)
            {
                *destination = {};
                return destination;
            }

            // A deferred action can outlive its group. 0x1A0064 reads its leader
            // and 0x1A0086 reads the anchor before either pointer is checked.
            black::Formation group;
            if (member->Group && foundry::GetRunner().Machine->ReadMemory(member->Group.GetAddress(), std::as_writable_bytes(std::span(&group, 1))) &&
                IsLive(*manager, world->Local, group.Leader))
            {
                if (IsLive(*manager, world->Local, member->Anchor))
                    return original(member, destination);
                const LeaderScope temporary = { *member, std::exchange(member->Anchor, group.Leader) };
                return original(member, destination);
            }

            const auto follower = std::ranges::find_if(manager->Brains, [&](const AIBrain& brain)
            {
                return &brain == member->Brain.Get() && brain.IsRunning() && !brain.Remove;
            });
            *destination = follower != manager->Brains.end() ? follower->Body->Position : Vector4{};
            return destination;
        });
        return true;
    }
}
