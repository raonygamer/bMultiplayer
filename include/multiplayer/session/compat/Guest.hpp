#pragma once

#include <multiplayer/protocol/compat/Title.hpp>

/// Guest-only online adapter. No native session state crosses this boundary.
namespace multiplayer::session::compat
{
    /// Online provider payloads are unreliable and unordered on both channels.
    enum class Channel : std::uint8_t
    {
        Game = 0, ///< Framed title, campaign and game messages.
        Seat = 1, ///< Unframed lobby identifier followed by a seat byte.
    };

    /// Callback context retained by the provider, separate from the untrusted packet.
    struct Route
    {
        std::uint64_t Generation = 0;    ///< Token returned by Begin for this provider request.
        protocol::compat::Peer Peer = 0; ///< Recipient on send, authenticated sender on receipt.
        std::string_view Socket;         ///< Provider socket associated with this batch.
        Channel Port = Channel::Game;    ///< Provider message channel.
    };

    /// One batch to send to the confirmed owner. All views expire on the next adapter call.
    struct Delivery
    {
        Route Destination;                                 ///< Authenticated route to use for each message.
        std::span<const protocol::compat::Bytes> Messages; ///< Unordered provider datagrams.
    };

    /// State visible to an online frontend on the adapter's owning thread.
    enum class Stage : std::uint8_t
    {
        Idle,      ///< No connection.
        Joining,   ///< Awaiting authenticated lobby membership.
        Assigning, ///< Waiting for an owner-issued game seat.
        Greeting,  ///< Waiting for a matching title heartbeat.
        Waiting,   ///< Owner connected, title lobby closed.
        Ready,     ///< Owner's selection is visible.
        Starting,  ///< Locked page, repeat the acknowledgement until loading.
    };

    /// Reason a route was retired, for display or retry decisions.
    enum class Failure : std::uint8_t
    {
        None,         ///< Leave requested or connection still live.
        Timeout,      ///< Outstanding operation or owner messages expired.
        RoomChanged,  ///< Membership no longer matches the confirmed directory entry.
        OwnerChanged, ///< Drop the former route before attempting another owner.
        SeatChanged,  ///< Reassignment or conflicting owner data.
    };

    /// Owns reassembly, timers and guest admission for a single provider session.
    /// @note Serialize calls on one thread. Keep the object across reconnects so
    /// delayed callbacks retain their original generation. Never infer a Route from packet bytes.
    class MULTIPLAYER_API Guest
    {
    public:
        Guest() = default;                       ///< Starts disconnected.
        Guest(const Guest&) = delete;            ///< Each route has one owner.
        Guest& operator=(const Guest&) = delete; ///< Never duplicate provider state.

        /// @param selected Result of a public or exact invite lookup.
        /// @param local Provider handle for this installation.
        /// @param identity Room-scoped reconnect key and current incarnation.
        /// @param now Monotonic milliseconds.
        /// @return Nonzero generation to capture before joining, or zero for invalid input or an active route.
        std::uint64_t Begin(const protocol::compat::Listing& selected, protocol::compat::Peer local, protocol::compat::Identity identity, std::uint64_t now) noexcept;

        /// @param token Captured join generation.
        /// @param lobby Fresh snapshot from the provider after successful membership or a change.
        /// @param member Local provider member ID for private seat comparisons. Never retained.
        /// @param now Monotonic milliseconds.
        /// @return Whether the current membership was accepted.
        bool Confirm(std::uint64_t token, const protocol::compat::Lobby& lobby, std::string_view member, std::uint64_t now) noexcept;

        /// @param source Provider callback metadata captured for this route.
        /// @param datagram A single provider payload.
        /// @param now Monotonic milliseconds.
        /// @return True for an accepted complete message. Partial frames and unrelated traffic never extend deadlines.
        bool Receive(const Route& source, protocol::compat::Bytes datagram, std::uint64_t now) noexcept;

        /// @param now Monotonic milliseconds.
        /// @return Any immediate request, retry or heartbeat. Poll regularly while the guest lobby is open.
        Delivery Poll(std::uint64_t now) noexcept;

        /// @param token Generation to retire on leave or loss of provider membership.
        void Leave(std::uint64_t token) noexcept;

        /// @return Current admission stage.
        Stage GetStage() const noexcept
        {
            return stage;
        }

        /// @return Why the previous connection ended.
        Failure GetFailure() const noexcept
        {
            return failure;
        }

        /// @return One-based seat, zero until assigned.
        std::uint8_t GetSeat() const noexcept
        {
            return seat;
        }

        /// @return Current host page and rules, with a zero page until the first valid heartbeat.
        const protocol::compat::Title& GetTitle() const noexcept
        {
            return title;
        }

    private:
        /// @param now Monotonic milliseconds.
        /// @return Whether the route and its handshake are still current.
        bool Active(std::uint64_t now) noexcept;

        /// @param number Seat assigned by the owner.
        /// @param now Monotonic milliseconds.
        void Assign(std::uint8_t number, std::uint64_t now) noexcept;

        /// @param reason Cause for retiring this generation.
        void Close(Failure reason) noexcept;

        Stage stage = Stage::Idle;                                               ///< Provider and title admission state.
        Failure failure = Failure::None;                                         ///< Last disconnection reason.
        protocol::compat::Listing room;                                          ///< Entry selected before the provider join.
        protocol::compat::Identity guest;                                        ///< Cleared on every exit.
        protocol::compat::Title title;                                           ///< Latest verified owner settings.
        std::uint64_t generation = 0;                                            ///< Monotonically increasing local epoch.
        std::uint64_t last = 0;                                                  ///< Start time of this stage or last valid owner message.
        std::uint64_t sent = 0;                                                  ///< Time of the previous request or heartbeat.
        bool pending = false;                                                    ///< State changed, send without waiting for the timer.
        std::uint8_t seat = 0;                                                   ///< Assigned game seat.
        std::uint8_t occupied = 0;                                               ///< Private roster assignments belonging to other members.
        std::uint32_t serial = 0;                                                ///< Outgoing frame sequence across route changes.
        protocol::compat::Encoder encoder;                                       ///< Reusable send buffer.
        protocol::compat::Decoder decoder;                                       ///< Partial messages from this generation only.
        std::array<std::uint8_t, protocol::compat::Envelope::MaxPacket> scratch; ///< Outgoing seat or title data.
        protocol::compat::Bytes request;                                         ///< Current unframed request.
    };
}
