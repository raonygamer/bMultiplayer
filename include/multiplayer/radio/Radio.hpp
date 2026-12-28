#pragma once

#include <multiplayer/API.hpp>

#include <memory>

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
    /// User-visible state of the local microphone.
    enum class Microphone
    {
        Closed,     ///< Push-to-talk released.
        Opening,    ///< Waiting for the selected device and permission.
        Live,       ///< Recording while the user holds the binding.
        Unavailable ///< Access denied or device unavailable.
    };

    /// Voice indicators read by the native HUD.
    struct Status
    {
        Microphone Input = Microphone::Closed; ///< No local talk indicator without an active press.
        SeatMask Speakers = 0;                 ///< Remote players with audio in the current device block.
        bool Silent = false;                   ///< A voice packet arrived but no playback device was available.
    };

    /// Title-thread endpoint and lifetime owner of the local audio worker.
    class MULTIPLAYER_API Radio final
    {
    public:
        /// @param host Main audio output, alive until after mod shutdown.
        explicit Radio(const foundry::host::platform::AudioOutput* host);
        /// Joins the worker and closes both streams before the runtime releases audio.
        ~Radio();

        /// @param network Admitted room and current occupants.
        /// @param pressed Focused push-to-talk input, false while menus capture the controls.
        void Update(session::Session& network, bool pressed);

        /// @return Snapshot for the current frame.
        const Status& GetStatus() const noexcept
        {
            return status;
        }

    private:
        class Worker;
        const foundry::host::platform::AudioOutput* output; ///< Non-owning parent stream.
        std::unique_ptr<Worker> worker;                     ///< Started only for a human in a room with a peer.
        Status status;                                      ///< Presentation only.
        std::uint32_t owner = 0;                            ///< Current local seat incarnation.
        std::uint32_t press = 0;                            ///< Unique generation for each key press.
        std::uint32_t serial = 0;                           ///< Only transmitted blocks advance the wire sequence.
        bool held = false;                                  ///< The current stream belongs to an uninterrupted press.
        bool blocked = false;                               ///< Require release after joining mid-press or losing the input lease.
        bool sent = false;                                  ///< A release marker is due when the key goes up.
    };
}
