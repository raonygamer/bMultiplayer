#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::session
{
    /// Fixed-capacity in-order queue. A full receiver withholds the cumulative receipt.
    ///
    /// @tparam Type Shot or world stream. Each keeps only the space its largest payload needs.
    template <protocol::Kind Type>
    class MULTIPLAYER_API RecordQueue
    {
        static_assert(Type == protocol::Kind::Shots || Type == protocol::Kind::World);

    public:
        static constexpr std::size_t Width = Type == protocol::Kind::Shots ? 544 : 138; ///< Maximum wire bytes, including the sequence.
        static constexpr std::size_t Depth = Type == protocol::Kind::Shots ? 32 : 96;   ///< Bounded backlog per participant.
        /// @param data Complete wire record.
        /// @param assign Assign a sequence on the sending side.
        /// @param now Monotonic time in milliseconds.
        /// @return Whether the record was appended.
        bool Push(Bytes data, bool assign, std::uint64_t now = 0) noexcept;
        /// @param sequence Last contiguous record taken by the remote.
        void Acknowledge(std::uint32_t sequence) noexcept;
        /// @param output Destination including the eight-byte batch prefix.
        /// @param now Monotonic send time.
        /// @return Number of bytes in the batch or zero for no records.
        std::size_t Pack(protocol::Output output, std::uint64_t now = 0) const noexcept;
        /// @param output Destination without the sequence field.
        /// @param now Monotonic delivery time.
        /// @param earliest Discard records queued before this local timestamp, keeping the stream sequence.
        /// @return Required byte count, consuming only if the record fits.
        std::size_t Take(protocol::Output output, std::uint64_t now = 0, std::uint64_t earliest = 0) noexcept;

        /// @return Number of records awaiting receipt or consumption.
        std::size_t Size() const noexcept
        {
            return count;
        }

        /// @return Number of additional records that can be accepted.
        std::size_t Available() const noexcept
        {
            return entries.size() - count;
        }

        /// @return Last accepted sequence.
        std::uint32_t GetSequence() const noexcept
        {
            return last;
        }

        /// Clears all records and restarts the sequence.
        void Reset() noexcept;

    private:
        /// Record with the original timestamp for aging in transit.
        struct Record
        {
            std::array<std::uint8_t, Width> Data; ///< Sequence and payload.
            std::size_t Size;                     ///< Valid bytes.
            std::uint64_t Queued;                 ///< Local time of initial enqueue.

            /// @param output Destination without the sequence number.
            /// @param now Monotonic time, including any retries.
            void Copy(protocol::Output output, std::uint64_t now) const noexcept;
        };

        std::array<Record, Depth> entries; ///< Circular buffer.
        std::size_t first = 0;             ///< Oldest record.
        std::size_t count = 0;             ///< Pending records.
        std::uint32_t last = 0;            ///< Last assigned or received serial.
    };

    /// Independent reliable streams for one direction of a participant's connection.
    struct RecordStreams
    {
        RecordQueue<protocol::Kind::Shots> Shots; ///< Sixteen pellets fit a single shot.
        RecordQueue<protocol::Kind::World> World; ///< Combat and replayable mission events.
    };
}
