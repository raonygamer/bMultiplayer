#include "Scenario.hpp"

#include <foundry/GAddress.hpp>
#include <foundry/GAllocator.hpp>
#include <foundry/black/AI.hpp>
#include <foundry/black/MissionObjects.hpp>

#include <algorithm>
#include <array>
#include <bitset>

namespace multiplayer::tests
{
    using namespace black;
    using namespace foundry::debug::http;

    namespace
    {
        /// 0x1C31C8 appends one Vector4 per hostile, stopping at five.
        struct ThreatList
        {
            std::array<Vector4, 5> Points; ///< Character positions displaced to chest height.
            std::uint32_t Count;           ///< Number of results written.
        };

        static_assert(offsetof(ThreatList, Count) == 0x50);

        /// Input sphere and list passed through the title mapping on a 16-byte boundary.
        struct Search
        {
            Vector4 Sphere;    ///< Position and search radius.
            ThreatList Nearby; ///< Output of 0x1C30D0.
        };
    }

    JSON Scenario::Threats(std::uint64_t id)
    {
        auto* ai = AIManager::Get();
        if (!ai || !id)
            return {};
        for (const auto& brain : ai->Brains)
        {
            if (!brain.IsRunning() || brain.Remove || brain.Body->Object.ID() != id)
                continue;
            auto block = foundry::GAllocator::Allocate(sizeof(Search) + 15);
            if (!block)
                return {};
            auto scratch = GPointer<Search>((block.GetAddress() + 15) & ~15u);
            *scratch = {};
            scratch->Sphere = brain.Body->Position;
            scratch->Sphere[3] = .5f;
            const GFunction<GPointer<Character>(InRegister<bjit::guest::Register::ECX, GPointer<Vector4>>)> nearest(foundry::GAddress{ 0x001C2F30 });
            const GFunction<void(InRegister<bjit::guest::Register::EDX, GPointer<ThreatList>>, GPointer<Vector4>)> gather(foundry::GAddress{ 0x001C30D0 });
            const auto position = GPointer<Vector4>::Of(&scratch->Sphere);
            const auto enemy = nearest(position);
            gather(GPointer<ThreatList>::Of(&scratch->Nearby), position);
            const auto result = scratch->Nearby;
            foundry::GAllocator::Free(block);
            return { { "nearest", enemy ? enemy->Object.ID() : 0 }, { "points", std::span(result.Points).first(std::min<std::size_t>(result.Count, result.Points.size())) } };
        }
        return {};
    }

    JSON Scenario::Saturate()
    {
        auto* ai = AIManager::Get();
        auto* pool = CharacterPool::Get();
        if (!ai || !pool || !ai->Used || !ai->Count || ai->Count > 64 || pool->Count >= pool->Capacity)
            return {};
        // Simulate pressure only during the native room check. Never replace
        // a live actor's entry or reclaim a slot the title just released.
        std::bitset<64> reserved;
        for (unsigned i = 0; i < ai->Count; ++i)
        {
            if (ai->Used[i])
                continue;
            reserved.set(i);
            ai->Used[i] = 1;
        }
        const auto before = pool->Count;
        const bool room = CharacterPool::MakeRoom(GPointer<CharacterPool>::Of(pool));
        for (unsigned i = 0; i < ai->Count; ++i)
            if (reserved.test(i))
                ai->Used[i] = 0;
        return { { "reserved", reserved.count() }, { "room", room }, { "before", before }, { "after", pool->Count } };
    }
}
