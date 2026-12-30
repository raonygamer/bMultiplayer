#pragma once

#include <multiplayer/protocol/Screen.hpp>
#include <multiplayer/session/VoiceInbox.hpp>

namespace multiplayer::session
{
    class Session;

    /// Host-routed opt-in screen streams. The dedicated server only inspects envelopes.
    class MULTIPLAYER_API Sharing final
    {
    public:
        /// @param owner Authenticated room and its monotonic clock.
        explicit Sharing(Session& owner) noexcept;

        /// @param slot Human seat, including the local one.
        /// @return Current publication and capabilities, or an inactive offer.
        protocol::ScreenSignal GetOffer(std::uint8_t slot) const noexcept;
        /// @param quality Fixed canvas and cadence for a new consent grant.
        /// @param audio Whether the grant includes playback audio.
        /// @return True when a connected human published a new offer.
        bool Publish(platform::ShareQuality quality, bool audio) noexcept;
        /// End this publication without affecting a subscription.
        void Withdraw() noexcept;
        /// @param slot Remote publisher.
        /// @param video Subscribe to the encoded picture.
        /// @param audio Subscribe to shared playback.
        /// @return True for an available stream and nonempty selection.
        bool Watch(std::uint8_t slot, bool video, bool audio) noexcept;
        /// Clear picture, sound and the subscription immediately.
        void Leave() noexcept;
        /// @return Selected seat, or Unassigned on withdrawal or replacement.
        std::uint8_t GetSource() const noexcept;
        /// @return Union of the components requested from this publisher.
        std::uint8_t GetAudience() const noexcept;
        /// @return Tracks whose last listener left since the previous capture update.
        std::uint8_t TakeReleased() noexcept;

        /// @return Local room lifetime, including resets between two title frames.
        std::uint32_t GetMembership() const noexcept
        {
            return membership;
        }

        /// @return True once per viewer joining or requesting recovery.
        bool TakeRefresh() noexcept;
        /// Ask the publisher to restart prediction at an independent picture.
        void Refresh() noexcept;
        /// @param bytes Newest Annex B access unit, exchanged for reusable capacity.
        /// @param key Whether this picture is independently decodable.
        /// @return Whether the frame joined the bounded outgoing queue.
        bool Submit(std::vector<std::byte>& bytes, bool key);
        /// @param voice One compressed playback packet, independent of the microphone.
        void Play(const protocol::Voice& voice);

        /// @param bytes Reusable decoder input.
        /// @param key Whether the frame is independently decodable.
        /// @return One complete picture from the explicit subscription.
        bool Read(std::vector<std::byte>& bytes, bool& key) noexcept;
        /// @return Next playback frame, if subscribed to audio.
        std::optional<protocol::Voice> Listen() noexcept;

    private:
        friend class Session;
        using Signal = protocol::ScreenSignal;   ///< Subscription and publication state.
        using Picture = protocol::ScreenPicture; ///< Reliable fragment.

        /// One active occupant's publication and bounded relay allowance.
        struct Link
        {
            Signal State;                ///< Latest offer and watch selection.
            std::uint32_t ID = 0;        ///< Owner of the offer.
            std::uint64_t Expires = 0;   ///< A stalled peer cannot keep an encoder open.
            std::uint64_t Commands = 0;  ///< Burst-limited control allowance.
            std::uint64_t BytesDue = 0;  ///< Byte budget deadline in microseconds.
            std::uint64_t FramesDue = 0; ///< Picture budget deadline in microseconds.
            std::uint32_t Serial = 0;    ///< Last picture started.
            std::uint32_t Next = 0;      ///< Next byte of an in-progress picture.
            std::uint32_t Total = 0;     ///< Declared full size, zero before first picture.
            bool Key = false;            ///< Every fragment must agree.
            VoiceInbox Sound;            ///< Separate serial and packet budget from voice.
        };

        /// Complete or in-flight picture, reused between title frames.
        struct Image
        {
            std::vector<std::byte> Bytes; ///< Contiguous Annex B data.
            bool Key = false;             ///< Random access point.
        };

        /// Revoke the entire local publication and subscription on room changes.
        void Reset() noexcept;
        /// @param previous State of a removed or updated participant before this change.
        void Release(const Signal& previous) noexcept;
        /// @param slot Seat whose identity changed.
        void Clear(std::uint8_t slot) noexcept;
        /// Publish changes and pace large keyframes after higher-priority traffic.
        void Update();
        /// @param slot Seat to inspect.
        /// @return Participant identity only while the seat is connected.
        std::uint32_t Occupant(std::uint8_t slot) const noexcept;
        /// @param source Publisher.
        /// @param track Audio or Video.
        /// @return Current subscribers including a listening host.
        SeatMask AudienceFor(std::uint8_t source, std::uint8_t track) const noexcept;
        /// @param header Authenticated control or playback header.
        /// @param body Validated payload.
        void Receive(const protocol::Header& header, Bytes body);
        /// @param frame Authenticated video fragment.
        void Receive(const Picture& frame);
        /// @param source Authenticated publisher.
        /// @param state Validated request.
        void Adopt(std::uint8_t source, const Signal& state) noexcept;
        /// @param source Originating route.
        /// @param targets Interested remote seats.
        /// @param type Reliable control or datagram sound.
        /// @param serial Audio sequence, unused for control.
        /// @param body Borrowed until the call returns.
        /// @return Whether all required sends succeeded.
        bool Send(std::uint8_t source, SeatMask targets, protocol::Kind type, std::uint32_t serial, Bytes body);
        /// @param frame Original fragment, rewritten to the next hop.
        /// @param targets Interested remote seats.
        /// @return Whether all required sends succeeded.
        bool SendPicture(Picture& frame, SeatMask targets);
        /// Flush bounded video after the control state.
        void Flush();

        Session& session;                 ///< Parent, never retained by a worker.
        std::array<Link, Capacity> links; ///< Admission and budgets for this room.
        std::uint32_t generation = 0;     ///< Independent of the routing serial.
        std::uint32_t serial = 0;         ///< Local picture counter.
        std::uint64_t announce = 0;       ///< Deadline for repeating live state.
        std::uint64_t refresh = 0;        ///< Minimum interval between local IDR requests.
        std::uint8_t source = Unassigned; ///< Explicit selection, guarded by both IDs.
        bool changed = false;             ///< Notify on transitions including final withdrawal.
        bool requested = false;           ///< A viewer needs a new IDR.
        std::uint32_t membership = 0;     ///< Invalidates the local grant even across an immediate restart.
        std::uint8_t released = 0;        ///< Stop old media buffers before any new audience starts.
        bool discontinuity = false;       ///< Need a new encoder reference after dropping output.
        std::array<Image, 10> pending;    ///< One maximum keyframe plus 60 Hz pictures while it drains at 30 Hz.
        unsigned first = 0;               ///< Next outbound picture.
        unsigned queued = 0;              ///< Bounded encoder output count.
        std::size_t sent = 0;             ///< Partial keyframe progress.
        Image assembling;                 ///< Only the selected picture is assembled here.
        std::array<Image, 6> ready;       ///< Short access-unit queue, no decoded pixels.
        unsigned head = 0;                ///< Next complete received picture.
        unsigned count = 0;               ///< Pending decoder submissions.
        bool waiting = true;              ///< Discard predictive frames until a complete IDR.
    };
}
