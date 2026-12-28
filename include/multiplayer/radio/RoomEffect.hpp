#pragma once

#include <multiplayer/radio/Acoustics.hpp>

#include <foundry/host/apu/Reverb.hpp>
#include <foundry/host/apu/Voice.hpp>

namespace multiplayer::radio
{
    /// Voice-only room response on the decoder thread for listeners without a native send.
    class MULTIPLAYER_API RoomEffect
    {
    public:
        /// @param block One shared block of speech or silence, including mono room input.
        /// @param space Local enclosure or the game's existing effect.
        /// @param surround Whether the destination supports rear channels.
        /// @return Whether there is unplayed decay after this block.
        bool Render(OutputBlock& block, Space space, bool surround);
        /// Discard sound from muted or previous occupants and queued room transitions.
        void Reset() noexcept;

    private:
        foundry::host::apu::Reverb effect;                                                    ///< Uses the same DSP as the game's room bus.
        std::array<float, protocol::Voice::Samples * foundry::host::apu::SpeakerCount> wet{}; ///< Reused 5.1 buffer.
        Space active = Space::Native;                                                         ///< Last installed response.
        unsigned remaining = 0;                                                               ///< Blocks until the tail has decayed.
    };
}
