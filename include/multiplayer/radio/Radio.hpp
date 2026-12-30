#pragma once

#include <multiplayer/radio/VoiceGate.hpp>

#include <memory>

namespace foundry::host::apu
{
    class Mixer;
}

namespace foundry::host::platform
{
    class AudioOutput;
}

namespace multiplayer::session
{
    class Session;
}

namespace multiplayer::radio
{
    class RadioWorker;
    class RoomProbe;

    /// User-visible state of the local microphone.
    enum class Microphone
    {
        Closed,     ///< Push-to-talk released.
        Opening,    ///< Waiting for the selected device and permission.
        Listening,  ///< Voice activation enabled, below the threshold.
        Live,       ///< Transmitting from push-to-talk or the voice gate.
        Unavailable ///< Access denied or device unavailable.
    };

    /// Voice indicators read by the native HUD.
    struct Status
    {
        Microphone Input = Microphone::Closed; ///< No local talk indicator without an active press.
        SeatMask Speakers = 0;                 ///< Remote players with audio in the current device block.
        bool Silent = false;                   ///< A voice packet arrived but no playback device was available.
        SeatMask Direct = 0;                   ///< Talkers heard at their world position.
    };

    /// Title-thread endpoint and lifetime owner of the local audio worker.
    class MULTIPLAYER_API Radio final
    {
    public:
        /// @param host Main audio output, alive until after mod shutdown.
        /// @param mixer Shared speaker mix and room effect, optional for simple playback.
        Radio(const foundry::host::platform::AudioOutput* host, foundry::host::apu::Mixer* mixer);
        /// Joins the worker and closes both streams before the runtime releases audio.
        ~Radio();

        /// @param network Admitted room and current occupants.
        /// @param pressed Local authorization to capture, false while menus own controls.
        /// @param preferences Current user's radio settings.
        /// @param listener Optional spectator camera, borrowed only during this update.
        void Update(session::Session& network, bool pressed, const Preferences& preferences, const ViewFrame* listener);

        /// @return Snapshot for the current frame.
        const Status& GetStatus() const noexcept
        {
            return status;
        }

    private:
        const foundry::host::platform::AudioOutput* output; ///< Non-owning parent stream.
        foundry::host::apu::Mixer* bus;                     ///< Shared listener effects while the title is active.
        std::unique_ptr<RoomProbe> probe;                   ///< Local collision sampler for environments without a game response.
        std::unique_ptr<RadioWorker> worker;                ///< Started only for a human in a room with a peer.
        Status status;                                      ///< Presentation only.
        std::uint32_t owner = 0;                            ///< Current local seat incarnation.
        std::uint32_t press = 0;                            ///< Unique generation for each key press.
        std::uint32_t microphone = 0;                       ///< Beginning a new input invalidates queued blocks from the old one.
        std::uint32_t serial = 0;                           ///< Only transmitted blocks advance the wire sequence.
        std::uint64_t sampled = 0;                          ///< Last publication of local camera and microphone options in milliseconds.
        bool held = false;                                  ///< The current stream belongs to an uninterrupted press.
        bool blocked = false;                               ///< Require release after joining mid-press or losing the input lease.
        bool sent = false;                                  ///< A release marker is due when the key goes up.
    };
}
