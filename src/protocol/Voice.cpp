#include <multiplayer/protocol/Voice.hpp>

#include <opus.h>

namespace multiplayer::protocol
{
    bool Voice::Valid(Bytes payload) noexcept
    {
        if (payload.size() == 1)
            return !payload.front();
        if (payload.empty() || payload.size() > Limit)
            return false;
        const auto* data = payload.data();
        // Opus code zero means exactly one unpadded frame. No multistream,
        // aggregation or duration chosen by the remote sender.
        return !(data[0] & 3) && opus_packet_get_nb_channels(data) == 1 &&
               opus_packet_get_samples_per_frame(data, Rate) == Samples;
    }
}
