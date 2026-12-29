#pragma once

#include <multiplayer/protocol/Voice.hpp>

#include <span>
#include <vector>

namespace multiplayer::radio
{
    /// Shared mono receiver sounds, prepared once on the local voice worker.
    struct MULTIPLAYER_API ReceiverCues
    {
        std::array<std::vector<float>, 2> Starts; ///< Alternate key-down sounds.
        std::array<std::vector<float>, 2> Ends;   ///< Alternate release sounds.

        /// Prepare the static on either side of the Treneska calls. No dialogue is played.
        /// @param bank English speech bank on the mounted disc, or empty if unavailable.
        /// @return Only verified sections. A missing bank gives silent key changes.
        static ReceiverCues Read(std::span<const std::byte> bank);

        /// @param burst Transmission number, offset by seat.
        /// @param closing True for the sound after the last word.
        /// @return A verified cue, or an empty span when neither take is available.
        std::span<const float> Get(unsigned burst, bool closing) const noexcept;
    };
}
