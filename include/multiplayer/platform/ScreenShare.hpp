#pragma once

#include <multiplayer/Export.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <vector>

/// User-selected capture and remote playback.
namespace multiplayer::platform
{
    /// Scope of the optional audio source. A window picker alone never limits system loopback.
    enum class ShareAudio
    {
        Unavailable, ///< The platform supports video only.
        System,      ///< The entire selected playback device, including other applications.
        Playback     ///< Applications that allow playback capture under the user's projection grant.
    };

    /// State of the current explicit request. A revoked grant never restarts automatically.
    enum class ShareState
    {
        Idle,    ///< No permission pending or session in progress.
        Picking, ///< Waiting for the user's choice.
        Live,    ///< Permission granted. Media only runs for active viewers.
        Failed   ///< The picker or the capture backend was unavailable.
    };

    /// The fixed on-wire canvas and maximum frame rate for one authorized source.
    struct ShareQuality
    {
        int Width = 1280; ///< Display width in pixels.
        int Height = 720; ///< Display height in pixels.
        int Rate = 30;    ///< Maximum pictures per second.

        /// @return True only for an advertised combination of dimensions and cadence.
        constexpr bool IsValid() const noexcept
        {
            return (Rate == 15 || Rate == 30 || Rate == 60) && Width * 1LL * 9 == Height * 1LL * 16 &&
                   (Height == 360 || Height == 720 || Height == 1080 || Height == 1440);
        }

        /// @return Target H.264 bits per second, or zero on invalid configuration.
        constexpr int GetBitrate() const noexcept
        {
            if (!IsValid())
                return 0;
            constexpr int Rates[][3] = {
                { 750000, 1250000, 2000000 },
                { 2000000, 3500000, 5000000 },
                { 4000000, 6000000, 10000000 },
                { 7000000, 11000000, 18000000 }
            };
            const int column = (Rate >= 30) + (Rate == 60);
            return Rates[Height / 360 - 1][column];
        }

        /// @param other Negotiated canvas from the next frame.
        /// @return Whether both streams use identical dimensions and cadence.
        constexpr bool operator==(const ShareQuality& other) const noexcept = default;
    };

    /// Nonblocking title-thread interface to a single user-authorized screen source.
    class MULTIPLAYER_API ScreenShare final
    {
    public:
        static constexpr std::size_t Limit = 524288;    ///< Maximum bytes per Annex B access unit.
        static constexpr std::size_t QueueCapacity = 6; ///< Allow three 30 Hz ticks of jitter at 60 fps.

        /// No devices open before Start.
        ScreenShare();
        /// Revoke any grant and join the capture worker.
        ~ScreenShare();

        /// @return Whether the local build and system can request a source.
        static bool CanCapture() noexcept;
        /// @return Whether this installation supports video playback.
        static bool CanDecode() noexcept;
        /// @return The scope to display before the user opts into audio.
        static ShareAudio GetAudioScope() noexcept;

        /// @param audio Explicit permission to include audio in the indicated scope.
        /// @param quality Negotiated canvas and maximum cadence.
        /// @return Whether the request was queued for the system picker.
        bool Start(bool audio, ShareQuality quality = {});
        /// Revoke access immediately, including queued media and an outstanding picker.
        void Stop() noexcept;
        /// @return State of the latest request.
        ShareState GetState() const noexcept;
        /// @return Whether the sharing player authorized playback audio on the live share.
        bool HasAudio() const noexcept;
        /// @param video At least one viewer subscribed to video. Disabled on every new share.
        /// @param audio At least one listener subscribed to playback audio. Disabled on every new share.
        void SetAudience(bool video, bool audio) noexcept;
        /// @return Static label of the active encoder, empty when no encoder has opened.
        std::string_view GetEncoder() const noexcept;
        /// Request a self-contained frame for a new viewer or after packet loss.
        void RequestKeyframe() noexcept;
        /// @param annexB Receives one H.264 access unit. Reuse the vector on each call.
        /// @param key True for a random access frame with SPS and PPS.
        /// @return Whether a frame was available.
        bool ReadVideo(std::vector<std::byte>& annexB, bool& key);
        /// @param mono Receives 20 ms of 48 kHz float playback audio.
        /// @return Whether a complete block was available.
        bool ReadAudio(std::span<float, 960> mono) noexcept;

    private:
        friend class ScreenSource;
        /// Private capture queues and thread.
        struct Worker;
        std::unique_ptr<Worker> worker; ///< Started only by explicit request.
    };

    /// One remote stream. Reset before switching senders or leaving the viewing surface.
    class MULTIPLAYER_API ScreenDecoder final
    {
    public:
        /// The first complete keyframe starts the worker.
        ScreenDecoder();
        /// Stop accepting frames and join the worker.
        ~ScreenDecoder();

        /// Drop references and all queued input and output, including work in flight.
        void Reset() noexcept;
        /// @param annexB One complete bounded access unit.
        /// @param key True for an IDR with parameter sets.
        /// @param quality Expected canvas and cadence for this sender.
        /// @return Whether the frame was accepted. Request an IDR after rejection.
        bool Submit(std::span<const std::byte> annexB, bool key, ShareQuality quality = {});
        /// @return True once after an asynchronous decoder error. Request a new independent picture.
        bool TakeRefresh() noexcept;
        /// @param bgra Receives the latest negotiated tightly packed BGRA8 frame.
        /// @return Whether a new frame was available.
        bool Read(std::vector<std::byte>& bgra);

    private:
        /// Private playback queues and thread.
        struct Worker;
        std::unique_ptr<Worker> worker; ///< Owns all decoder resources.
    };
}
