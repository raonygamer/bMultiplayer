#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/session/RecordQueue.hpp>

#include <vector>

/// Per-participant transport and campaign replication.
namespace multiplayer::session
{
    /// Bounded transfer in one direction between a host and one guest.
    class MULTIPLAYER_API Baseline
    {
    public:
        /// @param data Host baseline.
        /// @param identity Fresh transfer number.
        void Set(Bytes data, std::uint32_t identity);
        /// @param body Validated fragment matching the active loads.
        /// @param sequence Header serial to exclude old transfers.
        void Append(Bytes body, std::uint32_t sequence);
        /// @param output Payload buffer.
        /// @param remote Most recent peer receipts.
        /// @param host Host load epoch.
        /// @param guest Guest load epoch.
        /// @return Fragment payload length or zero when done.
        std::size_t Pack(protocol::Output output, protocol::Receipts remote, std::uint8_t host, std::uint8_t guest) const noexcept;
        /// @param receipts State fields to update with the first missing chunk.
        void Confirm(protocol::Receipts& receipts) const noexcept;
        /// @param output Destination of the reassembled snapshot.
        /// @return Bytes required or zero until complete.
        std::size_t Take(protocol::Output output) noexcept;
        /// @param receipts Last acknowledgement received from the guest.
        /// @return Whether the guest acknowledged exactly the current complete transfer.
        bool Confirmed(const protocol::Receipts& receipts) const noexcept;
        /// Discards incomplete or obsolete transfers.
        void Reset() noexcept;

    private:
        std::vector<std::uint8_t> buffer; ///< At most MissionLimit bytes.
        std::uint32_t token = 0;          ///< Current transfer number.
        std::uint32_t serial = 0;         ///< Latest accepted fragment.
        std::uint32_t total = 0;          ///< Expected bytes.
        std::uint16_t next = 0;           ///< First outstanding fragment.
        bool ready = false;               ///< A complete unread baseline.
    };

    /// Independent state for one peer, reset on a change of participant.
    struct MULTIPLAYER_API Replication
    {
        RecordStreams Outgoing;                                         ///< Shots and world events awaiting receipts.
        RecordStreams Incoming;                                         ///< Shots and world events for the consumer.
        bool NeedsResync = false;                                       ///< The peer must rejoin before more world changes can be delivered.
        protocol::Receipts BaselineReceipt = {};                        ///< Progress validated against the current attempt, load and placement.
        Baseline Mission;                                               ///< Host-to-guest transfer.
        using ArmSample = std::array<std::uint8_t, protocol::ArmsSize>; ///< Payload of a single unreliable arm update.
        ArmSample OutgoingArms{};                                       ///< Staged local animation for the next state update.
        ArmSample IncomingArms{};                                       ///< Latest remote sample, overwritten when a packet is skipped.
        std::uint32_t ArmSerial = 0;                                    ///< Most recent accepted arm sequence.
        bool SendArms = false;                                          ///< A fresh local pose is available.
        bool HaveArms = false;                                          ///< A remote pose is waiting for the title.
        bool SeenArms = false;                                          ///< The incoming sequence is initialized.
        protocol::Buffer Actors;                                        ///< Latest NPC rows.
        std::size_t ActorBytes = 0;                                     ///< Pending bytes.
        std::uint32_t ActorSerial = 0;                                  ///< Most recent NPC datagram.
        /// @param stream Kind of record.
        /// @param data Payload without sequence.
        /// @param identity Transfer number for mission snapshots.
        /// @param now Monotonic time in milliseconds.
        /// @return Whether this payload fits the selected channel.
        bool Send(Stream stream, Bytes data, std::uint32_t identity, std::uint64_t now = 0);
        /// @param stream Requested channel.
        /// @param output Caller storage.
        /// @param now Monotonic time in milliseconds.
        /// @return Bytes needed to read the pending record, or zero for none.
        std::size_t Receive(Stream stream, protocol::Output output, std::uint64_t now = 0) noexcept;
        /// @param type Validated batch type.
        /// @param body Batch including receipts.
        /// @param now Monotonic time in milliseconds.
        void Accept(protocol::Kind type, Bytes body, std::uint64_t now = 0) noexcept;
        /// @param receipts Connection-wide record serials. Mission progress requires separate validation.
        void AcknowledgeRecords(protocol::Receipts receipts) noexcept;
        /// @return Acknowledgements for an outgoing state packet.
        protocol::Receipts GetReceipts() const noexcept;
        /// Clears all peer traffic.
        void Reset() noexcept;
    };
}
