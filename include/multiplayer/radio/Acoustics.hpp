#pragma once

#include <multiplayer/radio/VoiceGate.hpp>

#include <foundry/host/apu/Placement.hpp>

namespace multiplayer::radio
{
    /// Source of ambient reflections at the listener, independent of the speaker's location.
    enum class Space
    {
        Native,    ///< Game listener is active or voice reverb is off.
        Open,      ///< Open sky and few near surfaces.
        Sheltered, ///< Canopy or walls without a complete enclosure.
        Enclosed,  ///< Low ceiling with nearby walls.
        Hall       ///< High ceiling or broad interior.
    };

    /// Listener-relative routing information sampled on the title thread.
    struct SoundField
    {
        foundry::host::apu::Listener3D Listener{}; ///< Current camera, including spectating.
        std::array<Vector, Capacity> Heads{};      ///< Validated speaker positions in metres.
        Space Environment = Space::Native;         ///< One room for all speakers, including the distant route.
        SeatMask Nearby = 0;                       ///< Occupants resident in the listener's mission unit.
        bool Surround = false;                     ///< Whether to send sound to the rear speaker pair.
    };

    /// One block of voice audio before the game's speaker mix and reverb send.
    struct OutputBlock
    {
        Block Left{};          ///< Front left.
        Block Right{};         ///< Front right.
        Block RearLeft{};      ///< Back left.
        Block RearRight{};     ///< Back right.
        Block Room{};          ///< Shared listener reverb.
        unsigned Revision = 0; ///< Occupant generation and mute state.
        SeatMask Active = 0;   ///< Audible participants.
        SeatMask Direct = 0;   ///< Speakers in direct earshot.
    };

    /// Smoothly transfers one headset between positional speech and the squad radio.
    class MULTIPLAYER_API Acoustics
    {
    public:
        /// @param field Current listener and speaker positions.
        /// @param slot Seat of this talker.
        /// @param distance Range beyond which the transmitter goes to radio.
        /// @return Whether the talker is heard over the radio after applying hysteresis.
        bool Locate(const SoundField& field, std::uint8_t slot, float distance) noexcept;

        /// @param samples Decoded signal, preceding radio effects.
        /// @param signal Whether these are voice samples or the end of a burst.
        /// @param options Local playback preferences.
        /// @param output Shared mix block.
        void Add(const Block& samples, Signal signal, const Preferences& options, OutputBlock& output) noexcept;

        /// Forget position, gain and audio history when the seat is vacated.
        void Reset() noexcept;

    private:
        /// Smooth per-sample gains and interaural delay.
        struct Route
        {
            float Delay = 0; ///< Positive delays the left ear.
            float Front = 1; ///< Front pair gain.
            float Rear = 0;  ///< Rear pair gain.
            float Left = 1;  ///< Left pan law.
            float Right = 1; ///< Right pan law.
            float Radio = 1; ///< Distant transmission blend.
        };

        foundry::host::apu::Voice source; ///< Reused placement parameters for the console audio path.
        Route current;                    ///< Last applied route.
        Route target;                     ///< Destination for the next ramp.
        bool placed = false;              ///< Hysteresis has an earlier position.
        bool keyed = false;               ///< Previous signal had active speech.
        float low = 0;                    ///< Radio high-pass memory.
        float high = 0;                   ///< Radio low-pass memory.
        std::uint32_t noise = 51497;      ///< Local, uncorrelated squelch source.
    };
}
