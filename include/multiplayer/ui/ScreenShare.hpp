#pragma once

#include <cstdint>
#include <memory>
#include <string_view>

namespace multiplayer::session
{
    class Session;
}

namespace multiplayer::ui
{
    class RadioControl;

    /// Coordinates consent, subscriptions and the native full-screen viewer for a single room.
    class ScreenShare final
    {
    public:
        /// @param network Room owning the authenticated media transport.
        /// @param radio Local mute and per-player playback levels.
        ScreenShare(session::Session& network, RadioControl& radio);
        /// Stop both directions and release any native scene before unloading the mod.
        ~ScreenShare();

        /// @param eligible Fullscreen playback allowed in lobby, pause or spectator mode.
        /// @param menu Keep the floating picture clear of management controls.
        void Update(bool eligible, bool menu);

        /// @return Whether this system can select a local source.
        bool IsAvailable() const noexcept;
        /// @return Whether a remote stream can be watched on this system.
        bool CanWatch() const noexcept;
        /// @return Whether the local source is live.
        bool IsSharing() const noexcept;
        /// @return Whether a local request is waiting for consent or an initial frame.
        bool Pending() const noexcept;
        /// @param slot Room seat to inspect.
        /// @return Whether its current occupant has an active share.
        bool IsSharing(std::uint8_t slot) const noexcept;
        /// @param slot Room seat to inspect.
        /// @return Whether this occupant is selected, including suspended playback.
        bool IsWatching(std::uint8_t slot) const noexcept;
        /// @return Whether the viewer owns menu input.
        bool IsViewing() const noexcept;
        /// @return Current source or playback status for the management panel.
        std::string_view GetStatus() const noexcept;
        /// @return Scope of optional audio capture, empty for a video-only provider.
        std::string_view GetAudioLabel() const noexcept;

        /// @return Selected height in pixels at 16:9.
        int GetHeight() const noexcept;
        /// @return Selected maximum frames per second.
        int GetRate() const noexcept;
        /// @param height Encoded height for the next source.
        void SetHeight(int height) noexcept;
        /// @param rate Frame cadence for the next source.
        void SetRate(int rate) noexcept;

        /// @param audio Explicit opt-in to include playback audio with this request.
        void Start(bool audio);
        /// Revoke a pending or active source, including its audio.
        void Stop();
        /// @param slot Occupant whose presentation to inspect.
        /// @return Whether the source offers playback audio.
        bool HasAudio(std::uint8_t slot) const noexcept;
        /// @param slot Current participant to subscribe to while viewing is allowed.
        /// @param video Subscribe to the picture.
        /// @param audio Subscribe to playback sound.
        /// @param floating Start in a noninteractive corner overlay, including during play.
        void Watch(std::uint8_t slot, bool video = true, bool audio = true, bool floating = false);
        /// @param floating Switch between fullscreen and picture in picture without restarting playback.
        void SetFloating(bool floating);
        /// @return Whether the current picture can remain visible during normal play.
        bool IsFloating() const noexcept;
        /// @return Whether the selected stream includes the picture.
        bool HasPicture() const noexcept;
        /// @param direction Horizontal navigation step through the four screen corners.
        void Move(int direction) noexcept;
        /// @return Selected screen corner.
        std::string_view GetCorner() const noexcept;
        /// Close the viewer and forget the selected participant.
        void StopWatching();

    private:
        friend class ScreenViewer;
        /// @return Whether to place floating video beside the menu controls.
        bool IsDocked() const noexcept;
        /// @param viewer Removed overlay, possibly replaced before scene replay.
        void Closed(class ScreenViewer& viewer) noexcept;
        /// Owns media resources independently of the menu presenting the controls.
        struct State;
        std::unique_ptr<State> state; ///< Lifetime bounded by the campaign.
    };
}
