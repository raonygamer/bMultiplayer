#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/platform/Socket.hpp>
#include <multiplayer/session/Replication.hpp>

namespace multiplayer::session
{
    /// Host-routed eight-player session. All network work is bounded and nonblocking.
    class MULTIPLAYER_API Session final : public API
    {
    public:
        /// @param image Forty characters identifying the loaded XBE, valid through destruction.
        explicit Session(std::string_view image);
        /// Closes the transport and informs peers.
        ~Session();

        /// @copydoc API::Start
        bool Start(Role mode, std::string_view address, std::uint16_t port, std::string_view name) override;
        /// @copydoc API::Stop
        void Stop() noexcept override;
        /// @copydoc API::GetRoom
        Room GetRoom() const noexcept override;
        /// @copydoc API::GetSampleAge
        std::uint64_t GetSampleAge(std::uint8_t slot) const noexcept override;
        /// @copydoc API::GetParticipant
        std::uint32_t GetParticipant(std::uint8_t slot) const noexcept override;
        /// @copydoc API::GetPlayer
        const Player* GetPlayer(std::uint8_t slot) const noexcept override;
        /// @copydoc API::GetPath
        const Path* GetPath(std::uint8_t slot) const noexcept override;
        /// @copydoc API::Publish
        bool Publish(std::uint32_t channel, Bytes data) noexcept override;
        /// @copydoc API::GetValue
        Bytes GetValue(std::uint32_t channel) const noexcept override;
        /// @copydoc API::Send
        bool Send(std::uint8_t slot, Stream stream, Bytes data) override;
        /// @copydoc API::Receive
        std::size_t Receive(std::uint8_t slot, Stream stream, protocol::Output output) noexcept override;

        /// @copydoc API::GetOffers
        std::span<const Offer> GetOffers() const noexcept override;

        /// @param time Monotonic milliseconds.
        /// @return Whether to capture local and mission poses for this frame.
        bool IsSampleDue(std::uint64_t time) const noexcept;

        /// Receives the latest remote actions before updating the campaign.
        /// @param time Monotonic milliseconds.
        /// @param sample Local campaign state at this tick.
        void BeginFrame(std::uint64_t time, const Player& sample);

        /// Publishes the current poses, receipts and events after the campaign has run.
        void EndFrame();

    private:
        static constexpr unsigned Stale = 2000; ///< Hide old pose and mod data before transport timeout.

        /// One occupied room slot.
        struct Participant
        {
            platform::Endpoint Address = {}; ///< Physical peer, host and direct guests only.
            std::uint32_t ID = 0;            ///< Zero for a free slot.
            std::uint32_t Serial = 0;        ///< Most recent player state.
            std::uint64_t Heard = 0;         ///< Last accepted traffic.
            std::uint64_t Sampled = 0;       ///< Arrival of last pose.
            Path Steps = {};                 ///< Positions still available to consumers.
            Player Pose = {};                ///< Latest participant sample.
            bool Sample = false;             ///< A state has arrived.
        };

        /// Small host-authoritative replication channel.
        struct Value
        {
            std::uint32_t ID = 0;                                   ///< Mod-defined channel.
            std::uint32_t Serial = 0;                               ///< Last accepted update.
            std::uint64_t Updated = 0;                              ///< Local reception time.
            std::size_t Size = 0;                                   ///< Bytes of active data.
            std::array<std::uint8_t, protocol::MaxValue> Data = {}; ///< Payload owned by the room.
        };

        /// Host identity is shared by replies from different network interfaces.
        struct Advertisement
        {
            std::uint32_t ID = 0;   ///< Hosting incarnation.
            std::uint64_t Seen = 0; ///< Last reply on the selected interface.
        };

        /// @param from Physical sender.
        /// @param id Hosting incarnation.
        /// @param body Validated offer payload.
        void RecordOffer(platform::Endpoint from, std::uint32_t id, Bytes body) noexcept;
        /// @param index Participant whose lifetime ended.
        void Clear(std::uint8_t index) noexcept;
        /// Forgets peer identities and snapshots.
        void Reset() noexcept;
        /// @param index Destination slot.
        /// @param type Wire message.
        /// @param size Prepared payload length.
        /// @param endpoint Optional direct reply to an unassigned participant.
        void Transmit(std::uint8_t index, protocol::Kind type, std::size_t size, platform::Endpoint endpoint = {}) noexcept;
        /// @param from Physical source.
        /// @param packet Complete received datagram.
        void Dispatch(platform::Endpoint from, Bytes packet);
        /// @param header Validated host control header.
        /// @param body Validated roster or host channel.
        void Control(const protocol::Header& header, Bytes body);
        /// @param slot Confirmed logical destination.
        /// @param refresh Include periodic host control traffic.
        void Flush(std::uint8_t slot, bool refresh);
        /// @param channel Application identifier.
        /// @return Existing channel or first vacant entry.
        Value* Find(std::uint32_t channel) noexcept;

        std::array<Offer, 32> offers = {};              ///< Deduplicated LAN responses.
        std::array<Advertisement, 32> sources = {};     ///< Discovery metadata in offer order.
        std::size_t offerCount = 0;                     ///< Occupied entries.
        std::string_view identity;                      ///< Revision used by Hello.
        platform::Socket socket;                        ///< Open only in an active room.
        platform::Endpoint server;                      ///< Sole accepted guest-side endpoint.
        Room room;                                      ///< Local role and presence mask.
        std::uint32_t incarnation = 0;                  ///< Local session ID.
        std::uint32_t sequence = 0;                     ///< Outgoing packet serial.
        std::uint32_t rosterSerial = 0;                 ///< Latest membership revision.
        std::uint32_t transfer = 0;                     ///< Next baseline ID.
        std::uint64_t now = 0;                          ///< Current tick.
        std::uint64_t nextSend = 0;                     ///< Next state deadline in milliseconds times SampleRate.
        std::uint64_t nextControl = 0;                  ///< Roster or handshake deadline.
        std::array<char, 64> nickname = {};             ///< Local nickname.
        std::array<Participant, Capacity> peers = {};   ///< Indexed by room slot.
        std::array<Replication, Capacity> traffic;      ///< Per-destination receipts and queues.
        static constexpr std::size_t ModChannels = 16;  ///< Host values available to other mods.
        std::array<Value, ModChannels + 8> values = {}; ///< Mod values, two unit histories and campaign control.
        protocol::Buffer outgoing;                      ///< Scratch packet reused for each send.
    };
}
