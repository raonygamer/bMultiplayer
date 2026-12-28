#include <multiplayer/radio/RoomEffect.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::radio
{
    namespace
    {
        /// @param space Nearby walls and overhead cover.
        /// @return I3DL2 settings for one voice bus. Outdoors receives quiet, damped and later reflections.
        foundry::host::apu::Reverb::Listener Response(Space space) noexcept
        {
            switch (space)
            {
            case Space::Enclosed:
                return { { -760, -360, 0, .69f, .7f, -440, .007f, -100, .012f, 94, 98, 5000 } };
            case Space::Hall:
                return { { -850, -270, 0, 1.65f, .78f, -630, .024f, 80, .027f, 96, 90, 5000 } };
            case Space::Sheltered:
                return { { -1380, -650, 0, .93f, .59f, -510, .021f, -340, .031f, 74, 78, 5000 } };
            case Space::Open:
                return { { -1760, -1150, 0, .48f, .46f, -680, .055f, -580, .044f, 68, 62, 5000 } };
            case Space::Native:
                return {};
            }
            return {};
        }
    }

    void RoomEffect::Reset() noexcept
    {
        if (active != Space::Native)
            effect.Reset();
        active = Space::Native;
        remaining = 0;
    }

    bool RoomEffect::Render(OutputBlock& block, Space space, bool surround)
    {
        namespace apu = foundry::host::apu;
        if (space == Space::Native)
        {
            Reset();
            return false;
        }
        if (block.Active)
        {
            const auto response = Response(space);
            if (space != active)
            {
                effect.Set(response);
                active = space;
            }
            // Keep draining after the codec goes quiet without extending the speaking indicator.
            remaining = static_cast<unsigned>(std::ceil((response.Values[3] + .15f) * 50.f));
        }
        else if (!remaining)
            return false;
        else
            --remaining;
        wet.fill(0.f);
        effect.Run(block.Room, wet);
        block.Room.fill(0.f);
        for (std::size_t i = 0; i < block.Left.size(); ++i)
        {
            const auto* frame = wet.data() + i * apu::SpeakerCount;
            block.Left[i] += frame[apu::FrontLeft];
            block.Right[i] += frame[apu::FrontRight];
            if (surround)
            {
                block.RearLeft[i] += frame[apu::BackLeft];
                block.RearRight[i] += frame[apu::BackRight];
            }
            else
            {
                block.Left[i] += frame[apu::BackLeft] * .707f;
                block.Right[i] += frame[apu::BackRight] * .707f;
            }
        }
        if (!remaining)
            Reset();
        return remaining != 0;
    }
}
