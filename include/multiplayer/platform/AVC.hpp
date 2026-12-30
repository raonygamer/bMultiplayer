#pragma once

#include <multiplayer/platform/ScreenSource.hpp>

namespace multiplayer::platform
{
    /// Normalize per-encoder H.264 output to independently decodable Annex B keyframes.
    class AVC final
    {
    public:
        /// @param bytes Codec configuration in AVCDecoderConfigurationRecord, Annex B or raw NAL form.
        /// @return Whether the configuration is bounded and usable. Empty input leaves the cache unchanged.
        bool Configure(std::span<const std::byte> bytes);
        /// @param output Current authorized source.
        /// @param bytes One complete encoder output sample in Annex B or length-prefixed format.
        /// @return Whether the sample was compatible with the negotiated stream.
        bool Publish(ScreenSource& output, std::span<const std::byte> bytes);

    private:
        /// @param unit Parameter set without its prefix.
        /// @return Whether storage stayed within the per-header bound.
        bool Remember(std::span<const std::byte> unit);

        std::vector<std::byte> sequence;  ///< Latest SPS without its NAL prefix.
        std::vector<std::byte> picture;   ///< Latest PPS without its NAL prefix.
        std::vector<std::byte> converted; ///< Reused only for length-prefixed samples or missing in-band parameter sets.
        unsigned length = 0;              ///< Length field size from avcC, zero when unspecified.
    };
}
