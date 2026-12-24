#include <multiplayer/campaign/Actors.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/AI.hpp>
#include <foundry/black/Game.hpp>

#include <bjit/guest/Machine.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::campaign
{
    using black::Character;
    using black::CharacterPool;
    using black::FormationMember;
    using black::Vector4;
    using foundry::GPointer;

    namespace
    {
        /// @param pool Live characters in the current mission.
        /// @param local The player, outside the AI character pool.
        /// @param actor A possibly expired reference from a previous group arrangement.
        /// @return Whether an active controller still owns this body.
        bool IsLive(const CharacterPool& pool, const Character& local, GPointer<Character> actor)
        {
            if (!actor)
                return false;
            if (actor.Get() == &local)
                return local.LifeState == Character::Alive;
            return std::ranges::contains(pool.Active(), actor) && actor->Brain && actor->Brain->IsRunning() &&
                   !actor->Brain->Remove && actor->LifeState == Character::Alive;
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
            const auto* pool = CharacterPool::Get();
            const auto* world = black::World::Get();
            if (!member || !pool || !world)
            {
                *destination = {};
                return destination;
            }

            // A deferred action can outlive its group. 0x1A0064 reads its leader
            // and 0x1A0086 reads the anchor before either pointer is checked.
            black::Formation group;
            if (member->Group && foundry::GetRunner().Machine->ReadMemory(member->Group.GetAddress(), std::as_writable_bytes(std::span(&group, 1))) &&
                IsLive(*pool, world->Local, group.Leader))
            {
                if (IsLive(*pool, world->Local, member->Anchor))
                    return original(member, destination);
                const LeaderScope temporary = { *member, std::exchange(member->Anchor, group.Leader) };
                return original(member, destination);
            }

            const auto actors = pool->Active();
            const auto follower = std::ranges::find_if(actors, [&](auto actor)
            {
                return actor && actor->Brain && actor->Brain == member->Brain && actor->Brain->IsRunning() && !actor->Brain->Remove;
            });
            *destination = follower != actors.end() ? (*follower)->Position : Vector4{};
            return destination;
        });
        return true;
    }
}
