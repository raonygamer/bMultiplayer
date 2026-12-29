#include <multiplayer/campaign/Sightline.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/black/Game.hpp>

#include <cmath>

namespace multiplayer::campaign
{
    Sightline::~Sightline()
    {
        foundry::GAllocator::Free(allocation);
    }

    bool Sightline::Clear(black::World& world, const Vector& from, const Vector& to, black::WorldHit* obstacle)
    {
        using namespace black;
        if (!WorldHit::Trace)
            return false;
        for (unsigned i = 0; i < 3; ++i)
            if (!(std::abs(from[i]) < 32768.f && std::abs(to[i]) < 32768.f))
                return false;
        if (!arguments)
        {
            allocation = foundry::GAllocator::Allocate(sizeof(Arguments) + 15);
            if (!allocation)
                return false;
            arguments = GPointer<Arguments>((allocation.GetAddress() + 15) & ~15u);
        }
        arguments->From = { from[0], from[1], from[2], 0 };
        arguments->To = { to[0], to[1], to[2], 0 };
        const bool hit = WorldHit::Trace(GPointer<Vector4>::Of(&arguments->From), GPointer<Vector4>::Of(&arguments->To), GPointer<World>::Of(&world), WorldHit::Ground, 0, 0, GPointer<WorldHit>::Of(&arguments->Hit));
        if (hit && obstacle)
            *obstacle = arguments->Hit;
        return !hit;
    }
}
