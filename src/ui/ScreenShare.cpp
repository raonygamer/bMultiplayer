#include <multiplayer/ui/ScreenShare.hpp>

#include <foundry/Runner.hpp>
#include <foundry/Runtime.hpp>
#include <multiplayer/radio/ScreenSound.hpp>
#include <multiplayer/session/Session.hpp>
#include <multiplayer/ui/RadioControl.hpp>
#include <multiplayer/ui/ScreenViewer.hpp>

#include <utility>

namespace multiplayer::ui
{
    using platform::ShareState;
    using Signal = protocol::ScreenSignal;

    struct ScreenShare::State
    {
        session::Session& Network;                                                     ///< Campaign owns the registration.
        RadioControl& Radio;                                                           ///< Shares local gain and mute settings.
        session::Sharing& Channel = Network.GetSharing();                              ///< Only the channel touches links.
        platform::ShareQuality Quality;                                                ///< Settings of the next request.
        platform::ScreenShare Capture;                                                 ///< Local consent grant.
        platform::ScreenDecoder Decoder;                                               ///< Open only after a selected keyframe.
        radio::ScreenSound Sound = radio::ScreenSound(foundry::GetHost().AudioOutput); ///< Playback is not microphone activity.
        std::vector<std::byte> Encoded;                                                ///< Encoder-to-router handoff.
        std::vector<std::byte> Incoming;                                               ///< Router-to-decoder handoff.
        ScreenViewer* Viewer = nullptr;                                                ///< Borrowed from the scene stack.
        std::uint32_t Publisher = 0;                                                   ///< Participant that opened the system picker.
        std::uint32_t Membership = 0;                                                  ///< Room at the time the system picker was opened.
        bool Menu = false;                                                             ///< Dock above the footer while navigating the menus.
        unsigned Corner = 2;                                                           ///< Lower right by default.
        bool Eligible = false;                                                         ///< Fullscreen and audio-only playback allowed.
        bool Watching = false;                                                         ///< Has a local selection, including audio-only.
        bool Floating = false;                                                         ///< An overlay releases input to the underlying scene.
        bool Failed = false;                                                           ///< Source failed before or after selection.

        /// @param service Network that outlives this controller.
        /// @param levels Per-participant playback levels.
        State(session::Session& service, RadioControl& levels) :
            Network(service),
            Radio(levels)
        {
        }

        /// @return Local human identity, excluding a dedicated server or a pending join.
        std::uint32_t Identity() const noexcept
        {
            const auto room = Network.GetRoom();
            const auto local = room.GetLocalPlayer();
            return local < Capacity && (room.Members & (1u << local)) ? Network.GetParticipant(local) : 0;
        }
    };

    ScreenShare::ScreenShare(session::Session& network, RadioControl& radio) :
        state(std::make_unique<State>(network, radio))
    {
    }

    ScreenShare::~ScreenShare()
    {
        StopWatching();
        Stop();
    }

    bool ScreenShare::IsAvailable() const noexcept
    {
        return state->Identity() && platform::ScreenShare::CanCapture();
    }

    bool ScreenShare::CanWatch() const noexcept
    {
        return state->Identity() && platform::ScreenShare::CanDecode();
    }

    bool ScreenShare::IsSharing() const noexcept
    {
        return state->Capture.GetState() == ShareState::Live;
    }

    bool ScreenShare::Pending() const noexcept
    {
        return state->Capture.GetState() == ShareState::Picking;
    }

    bool ScreenShare::IsSharing(std::uint8_t slot) const noexcept
    {
        return state->Channel.GetOffer(slot).Stream != 0;
    }

    bool ScreenShare::HasAudio(std::uint8_t slot) const noexcept
    {
        return state->Channel.GetOffer(slot).Flags & Signal::Sound;
    }

    bool ScreenShare::IsWatching(std::uint8_t slot) const noexcept
    {
        return slot < Capacity && state->Channel.GetSource() == slot;
    }

    bool ScreenShare::IsViewing() const noexcept
    {
        return state->Viewer && !state->Floating;
    }

    std::string_view ScreenShare::GetStatus() const noexcept
    {
        if (Pending())
            return "SELECT A SOURCE";
        if (state->Failed || state->Capture.GetState() == ShareState::Failed)
            return "SHARING UNAVAILABLE";
        if (IsSharing())
        {
            const auto tracks = state->Channel.GetAudience();
            if (!tracks)
                return "WAITING FOR VIEWERS";
            if (!(tracks & Signal::Video))
                return "AUDIO ONLY";
            const auto codec = state->Capture.GetEncoder();
            return codec.empty() ? "STARTING VIDEO" : codec;
        }
        return {};
    }

    std::string_view ScreenShare::GetAudioLabel() const noexcept
    {
        switch (platform::ScreenShare::GetAudioScope())
        {
        case platform::ShareAudio::System:
            return "SYSTEM AUDIO";
        case platform::ShareAudio::Playback:
            return "PLAYBACK AUDIO";
        default:
            return {};
        }
    }

    int ScreenShare::GetHeight() const noexcept
    {
        return state->Quality.Height;
    }

    int ScreenShare::GetRate() const noexcept
    {
        return state->Quality.Rate;
    }

    void ScreenShare::SetHeight(int height) noexcept
    {
        const platform::ShareQuality quality = { static_cast<int>(height * 16LL / 9), height, GetRate() };
        if (quality.IsValid() && !state->Publisher)
            state->Quality = quality;
    }

    void ScreenShare::SetRate(int rate) noexcept
    {
        auto quality = state->Quality;
        quality.Rate = rate;
        if (quality.IsValid() && !state->Publisher)
            state->Quality = quality;
    }

    void ScreenShare::Start(bool audio)
    {
        if (state->Publisher || !IsAvailable())
            return;
        state->Failed = !state->Capture.Start(audio && !GetAudioLabel().empty(), state->Quality);
        if (!state->Failed)
        {
            state->Publisher = state->Identity();
            state->Membership = state->Channel.GetMembership();
        }
    }

    void ScreenShare::Stop()
    {
        state->Publisher = 0;
        state->Sound.StopSending();
        state->Capture.Stop();
        state->Channel.Withdraw();
        state->Failed = false;
    }

    void ScreenShare::Watch(std::uint8_t slot, bool video, bool audio, bool floating)
    {
        if ((!state->Eligible && !(floating && video)) || (video && !CanWatch()) || !IsSharing(slot))
            return;
        StopWatching();
        if (!state->Channel.Watch(slot, video, audio))
            return;
        state->Watching = true;
        if (video)
        {
            auto& viewer = foundry::GetRuntime().GetScenes().Push<ScreenViewer>(*this, state->Decoder, state->Channel.GetOffer(slot).Quality);
            state->Viewer = &viewer;
            viewer.SetCorner(state->Corner);
            SetFloating(floating);
        }
    }

    void ScreenShare::SetFloating(bool floating)
    {
        if (!state->Viewer || (!floating && !state->Eligible))
            return;
        state->Floating = floating;
        state->Viewer->SetFloating(floating);
    }

    bool ScreenShare::HasPicture() const noexcept
    {
        return state->Viewer != nullptr;
    }

    bool ScreenShare::IsFloating() const noexcept
    {
        return state->Floating;
    }

    void ScreenShare::Move(int direction) noexcept
    {
        state->Corner = (state->Corner + (direction < 0 ? 3 : 1)) % 4;
        if (state->Viewer)
            state->Viewer->SetCorner(state->Corner);
    }

    std::string_view ScreenShare::GetCorner() const noexcept
    {
        constexpr std::array Names = { "TOP LEFT", "TOP RIGHT", "BOTTOM RIGHT", "BOTTOM LEFT" };
        return Names[state->Corner];
    }

    void ScreenShare::StopWatching()
    {
        if (!state->Watching)
            return;
        state->Watching = state->Floating = false;
        state->Channel.Leave();
        state->Sound.Silence();
        state->Decoder.Reset();
        if (auto* viewer = std::exchange(state->Viewer, nullptr))
            foundry::GetRuntime().GetScenes().Remove(*viewer);
    }

    void ScreenShare::Closed(ScreenViewer& viewer) noexcept
    {
        if (state->Viewer != &viewer)
            return;
        state->Viewer = nullptr;
        StopWatching();
    }

    bool ScreenShare::IsDocked() const noexcept
    {
        return state->Menu;
    }

    void ScreenShare::Update(bool eligible, bool menu)
    {
        auto& service = *state;
        service.Menu = menu;
        service.Eligible = eligible;
        if (!service.Publisher && !service.Watching)
            return;
        const auto local = service.Network.GetRoom().GetLocalPlayer();
        auto& channel = service.Channel;
        auto& capture = service.Capture;
        if (service.Publisher && (service.Identity() != service.Publisher || service.Membership != channel.GetMembership() || (!Pending() && !IsSharing())))
        {
            const bool failed = capture.GetState() == ShareState::Failed;
            Stop();
            service.Failed = failed;
        }
        std::uint64_t send = 0;
        std::uint64_t receive = 0;
        float level = 0.f;
        if (service.Publisher && IsSharing())
        {
            if (!IsSharing(local) && !channel.Publish(service.Quality, capture.HasAudio()))
            {
                Stop();
                return;
            }
            const auto tracks = channel.GetAudience();
            if (const auto released = channel.TakeReleased())
            {
                const auto remaining = tracks & ~released;
                capture.SetAudience(remaining & Signal::Video, remaining & Signal::Audio);
                if (released & Signal::Audio)
                    service.Sound.StopSending();
            }
            capture.SetAudience(tracks & Signal::Video, tracks & Signal::Audio);
            if (tracks & Signal::Audio)
                send = (std::uint64_t{ service.Publisher } << 32) | channel.GetOffer(local).Stream;
            if (tracks & Signal::Video)
            {
                if (channel.TakeRefresh())
                    capture.RequestKeyframe();
                bool key = false;
                for (int i = 0; i < 3 && capture.ReadVideo(service.Encoded, key); ++i)
                    if (!channel.Submit(service.Encoded, key))
                        capture.RequestKeyframe();
            }
        }
        const auto slot = channel.GetSource();
        if (service.Watching && (slot >= Capacity || (!eligible && !service.Floating)))
            StopWatching();
        if (service.Watching)
        {
            const auto offer = channel.GetOffer(slot);
            if (service.Viewer)
            {
                bool key = false;
                while (channel.Read(service.Incoming, key))
                    if (!service.Decoder.Submit(service.Incoming, key, offer.Quality))
                        channel.Refresh();
                if (service.Decoder.TakeRefresh())
                    channel.Refresh();
            }
            if (channel.GetOffer(local).Flags & Signal::Audio)
            {
                level = service.Radio.GetVolume(slot);
                receive = (std::uint64_t{ service.Network.GetParticipant(slot) } << 32) | offer.Stream;
            }
        }
        service.Sound.Update(channel, capture, send, receive, level);
    }
}
