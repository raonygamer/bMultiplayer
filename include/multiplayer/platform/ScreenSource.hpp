#pragma once

#include <multiplayer/platform/ScreenShare.hpp>

#include <cstdint>

/// Local consent, encoding and decoding services.
namespace multiplayer::platform
{
    /// Result of probing optional codecs and platform services off the title thread.
    struct ScreenFeatures
    {
        bool Capture = false;                       ///< A picker and an encoder are available.
        bool Decode = false;                        ///< A compatible H.264 decoder is available.
        ShareAudio Audio = ShareAudio::Unavailable; ///< Scope of the optional playback stream.
    };

    /// A single, non-reusable authorization request on the capture thread.
    class ScreenSource final
    {
    public:
        /// @return The capabilities of this platform and installation.
        static ScreenFeatures Probe();

        /// Authorize through the platform picker and stream until cancellation.
        /// @return Idle on cancellation or revocation, Failed on an unsupported or failed operation.
        ShareState Run();

        /// @return True when the owner has stopped or replaced the share.
        bool IsCancelled() const noexcept;
        /// Publish successful user consent before awaiting any viewers.
        /// @param allowAudio Whether the platform also granted any requested playback permission.
        void SetLive(bool allowAudio = true) noexcept;
        /// @return Whether to run video capture and encoding on this worker.
        bool HasAudience() noexcept;
        /// @return Whether to open the separately authorized playback source.
        bool HasAudioAudience() noexcept;
        /// @param name Static string literal describing the active encoder, or empty when idle.
        void SetEncoder(const char* name) noexcept;
        /// @return Fixed on-wire canvas and encoding target for this share.
        ShareQuality GetQuality() const noexcept;
        /// @return Whether to request system playback in addition to the selected surface.
        bool WantsAudio() const noexcept;
        /// @return Whether the next video sample should refresh the decoder.
        bool TakeKeyframe() noexcept;
        /// @param bytes Complete encoded Annex B access unit including parameter sets on IDR.
        /// @param key Whether the codec emitted a random access frame.
        /// @return False when an encoder produced an incompatible stream.
        bool Video(std::span<const std::byte> bytes, bool key);
        /// @param samples Mono, 48 kHz, normalized PCM. Empty on playback device loss.
        void Audio(std::span<const float> samples) noexcept;

    private:
        friend class ScreenShare;
        /// @param owner Shared queues kept alive through worker shutdown.
        /// @param id Current request identity.
        /// @param options Dimensions and rate of this request.
        /// @param audio Whether the player opted into system playback.
        ScreenSource(ScreenShare::Worker& owner, std::uint64_t id, ShareQuality options, bool audio);

        ScreenShare::Worker& output;    ///< Reused storage, borrowed for this request only.
        const std::uint64_t request;    ///< Never use an old grant for a later request.
        const ShareQuality quality;     ///< Fixed canvas and speed.
        std::uint64_t audience = 0;     ///< Last subscription epoch observed by this worker.
        std::uint64_t listeners = 0;    ///< Audio subscription epoch.
        const bool playback;            ///< Explicit opt-in for this request.
        std::vector<std::byte> staging; ///< Copy the compressed picture outside the shared queue lock.
    };

    /// Platform decoder used exclusively by the viewing worker.
    class VideoDecoder
    {
    public:
        /// @param quality Negotiated canvas and cadence.
        /// @return A fresh decoder, or null on failure.
        static std::unique_ptr<VideoDecoder> Open(ShareQuality quality);
        /// Release platform state on its creating thread.
        virtual ~VideoDecoder() = default;
        /// @param annexB One validated access unit.
        /// @param bgra Recyclable storage. Clear on a buffered frame.
        /// @return False if decoding must restart at a keyframe.
        virtual bool Decode(std::span<const std::byte> annexB, std::vector<std::byte>& bgra) = 0;
    };

    /// @param annexB A single Annex B access unit.
    /// @param key Whether an independently decodable frame is required.
    /// @param quality Negotiated canvas and cadence.
    /// @return Whether bounded progressive baseline video was supplied at the negotiated size.
    bool IsScreenFrame(std::span<const std::byte> annexB, bool key, ShareQuality quality) noexcept;
}
