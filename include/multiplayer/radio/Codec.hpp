#pragma once

#include <multiplayer/protocol/Voice.hpp>

#include <memory>
#include <optional>

/// Local radio audio, separate from the campaign simulation and title sound banks.
namespace multiplayer::radio
{
    using Block = std::array<float, protocol::Voice::Samples>; ///< Twenty milliseconds, one channel.

    /// One microphone encoder owned by the device worker.
    class MULTIPLAYER_API Encoder final
    {
    public:
        /// Select the appropriate Opus application before encoding starts.
        enum class Mode
        {
            Microphone, ///< Speech and optional radio effects.
            Playback    ///< Mixed system audio, no speech processing.
        };

        /// @param mode Source of this independently coded track.
        explicit Encoder(Mode mode = Mode::Microphone);
        /// Releases the private codec state.
        ~Encoder();

        /// @return Whether the codec initialized.
        bool IsReady() const noexcept;
        /// @param samples One complete frame of microphone input.
        /// @return The next numbered speech packet on success.
        std::optional<protocol::Voice> Encode(const Block& samples) noexcept;
        /// @return A release marker after speech, once per burst.
        std::optional<protocol::Voice> End() noexcept;

    private:
        struct State;
        std::unique_ptr<State> state; ///< Private Opus encoder.
        std::uint32_t serial = 0;     ///< Each release also consumes a serial.
        bool active = false;          ///< At least one packet has left the encoder.
    };

    /// Playback result for a single speaker.
    enum class Signal
    {
        Quiet,    ///< Buffering, idle, unavailable or deliberately muted.
        Voice,    ///< Freshly decoded speech.
        Repaired, ///< One missing packet covered by redundancy or the decoder.
        Release,  ///< Bounded squelch tail.
    };

    /// Bounded playout window for one occupant. All methods run on the same worker.
    class MULTIPLAYER_API Receiver final
    {
    public:
        /// Prepares the decoder. No device is opened here.
        Receiver();
        /// Releases the private codec state.
        ~Receiver();

        /// @param frame Packet from the matching participant, possibly out of order.
        void Push(const protocol::Voice& frame) noexcept;
        /// @param samples One frame to write, including silence during buffering.
        /// @return Kind of audio produced on this tick.
        Signal Render(Block& samples) noexcept;

        /// @return Whether another decoder tick is due.
        bool IsActive() const noexcept
        {
            return buffering;
        }

        /// Silences this speaker immediately on leave, mute or occupant change.
        void Reset() noexcept;

    private:
        struct State;
        std::unique_ptr<State> state;                          ///< Opus decoder and local filter state.
        std::array<std::optional<protocol::Voice>, 8> packets; ///< Bounded jitter window.
        std::uint32_t next = 0;                                ///< Serial due on the next decode.
        std::uint32_t floor = 0;                               ///< Last consumed serial, retained between successive bursts.
        unsigned lead = 0;                                     ///< Startup frames to wait for reordering.
        unsigned losses = 0;                                   ///< Consecutive missing frames.
        bool consumed = false;                                 ///< The stream has a valid serial floor.
        bool buffering = false;                                ///< A burst or its pre-roll is pending.
        bool playing = false;                                  ///< The decoder produced at least one voice frame.
    };
}
