#pragma once

#include <multiplayer/protocol/Voice.hpp>

#include <span>

namespace multiplayer::radio
{
    /// Shared mono receiver sounds, prepared once on the local voice worker.
    class MULTIPLAYER_API ReceiverCues
    {
    public:
        /// Prepare the static on either side of the Treneska calls. No dialogue is played.
        /// @param bank English speech bank on the mounted disc, or empty if unavailable.
        /// @return Whether all four sections matched. Missing sections use local noise.
        bool Prepare(std::span<const std::byte> bank) noexcept;

        /// @param burst Transmission number, offset by seat.
        /// @param closing True for the sound after the last word.
        /// @return One complete receiver cue in the voice mixer's sample format.
        std::span<const float> Get(unsigned burst, bool closing) const noexcept;

    private:
        static constexpr auto Opening = 9 * protocol::Voice::Samples;  ///< 180 ms, ducked by incoming speech.
        static constexpr auto Closing = 18 * protocol::Voice::Samples; ///< 360 ms, interruptible on the next word.
        std::array<std::array<float, Opening>, 2> starts{};            ///< Alternate key-down sounds.
        std::array<std::array<float, Closing>, 2> ends{};              ///< Alternate release sounds.
    };
}
