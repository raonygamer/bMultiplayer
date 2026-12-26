#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <bit>
#include <cstring>
#include <optional>

/// BKCO v19 datagrams. See licenses/ for the original campaign protocol notices.
namespace multiplayer::protocol
{
    static_assert(std::endian::native == std::endian::little && sizeof(float) == 4);
    inline constexpr std::size_t BatchLimit = 1170;         ///< Original BKCO limit for reliable batches.
    inline constexpr std::size_t HeaderSize = 20;           ///< Routing envelope.
    inline constexpr std::size_t StateSize = 179;           ///< Player and acknowledgements after the header.
    inline constexpr std::size_t ArmsSize = 62;             ///< Wrist, support and magazine frames with campaign context.
    inline constexpr std::size_t ChunkSize = 1100;          ///< Full mission fragment.
    inline constexpr std::size_t MissionLimit = 256 * 1024; ///< Maximum baseline.
    inline constexpr std::size_t NPCSize = 76;              ///< Single actor record.
    inline constexpr std::size_t NPCCount = 16;             ///< All native AI slots, even when there is no room for partners.
    /// IPv4/UDP plus the full 1244-byte snapshot fits a 1280-byte path.
    inline constexpr std::size_t DatagramSize = HeaderSize + 8 + NPCSize * NPCCount;
    static_assert(DatagramSize >= BatchLimit && DatagramSize + 28 <= 1280);
    inline constexpr std::size_t MaxValue = 256;                 ///< Bytes per mod channel.
    inline constexpr std::uint32_t FlowChannel = 0x574F4C46;     ///< FLOW, last host decision keyed by mission and generation.
    inline constexpr std::uint32_t CrossingChannel = 0x43525353; ///< CRSS, optional one-shot area crossing format.
    inline constexpr std::uint32_t GrenadeChannel = 0x47524E44;  ///< GRND, host grenade impact support.
    inline constexpr std::uint32_t LoadoutChannel = 0x52414547;  ///< GEAR, weapons assigned to mission characters.
    inline constexpr std::uint32_t PauseChannel = 0x53554150;    ///< PAUS, host pause keyed to the current attempt.
    inline constexpr std::uint32_t Magic = 0x4F434B42;           ///< BKCO on the wire.
    inline constexpr std::uint16_t Version = 19;                 ///< Includes equipped weapon.
    using Buffer = std::array<std::uint8_t, DatagramSize>;       ///< Reusable wire storage.
    using Output = std::span<std::uint8_t>;                      ///< Writable packet region.

    /// Wire message identifiers.
    enum class Kind : std::uint8_t
    {
        Hello = 1,   ///< Admission request with image identity.
        Welcome,     ///< Slot assignment.
        State,       ///< Participant sample.
        Bye,         ///< Departure.
        Shots,       ///< Reliable trigger events.
        World,       ///< Reliable world events.
        NPC,         ///< Host actor samples.
        Discover,    ///< LAN service query.
        Offer,       ///< Service reply.
        Mission,     ///< Host baseline fragment.
        Roster,      ///< Current session IDs.
        Full,        ///< No free slot.
        Value = 128, ///< bMultiplayer extension for host-owned mod channels.
        Arms,        ///< Optional first-person pose, separate from the retail-sized player record.
    };

    /// Aligned copy of the little-endian routing header.
    struct Header
    {
        std::uint32_t Signature = Magic;  ///< Packet family.
        std::uint16_t Revision = Version; ///< Wire revision.
        Kind Type = Kind::Hello;          ///< Payload layout.
        std::uint8_t Route = 0;           ///< Destination in upper nibble, sender in lower.
        std::uint32_t Session = 0;        ///< Sender incarnation.
        std::uint32_t Sequence = 0;       ///< Serial number.
        std::uint32_t Time = 0;           ///< Milliseconds at sender.
    };

    static_assert(sizeof(Header) == HeaderSize);

    /// BKCO's NPC packets leave the receipt word unused. Mark both loads
    /// and the streaming unit there without changing record size or offsets.
    struct Population
    {
        std::uint8_t Revision = 1;  ///< Zero for the original untagged format.
        std::uint8_t Unit = 0;      ///< Host's current unit.
        std::uint8_t Host = 0;      ///< Host generation which supplied the actors.
        std::uint8_t Guest = 0;     ///< Recipient generation known to the host.
        std::uint8_t Count = 0;     ///< Number of following character records.
        std::uint8_t Level = 0;     ///< Host level.
        std::uint16_t Reserved = 0; ///< Remaining BKCO padding.

        /// @param sender Last player sample from the host.
        /// @param receiver Guest state when consuming the packet.
        /// @return True if these actors belong to this attempt and area.
        bool Matches(const Player& sender, const Player& receiver) const noexcept
        {
            if (Level != receiver.Level || Level != sender.Level || sender.Unit != receiver.Unit)
                return false;
            return !Revision || (Revision == 1 && Unit == receiver.Unit && Host == sender.Load && Guest == receiver.Load);
        }
    };

    static_assert(sizeof(Population) == 8 && offsetof(Population, Count) == 4);

    /// Cumulative receipts carried separately for every logical peer.
    struct Receipts
    {
        std::uint32_t Token = 0; ///< Baseline identifier.
        std::uint16_t Next = 0;  ///< First missing chunk.
        std::uint32_t Shots = 0; ///< Last delivered shot.
        std::uint32_t World = 0; ///< Last delivered world record.
    };

    /// Reads an unaligned field after validating its enclosing message.
    /// @tparam T Wire scalar.
    /// @param bytes Validated packet or record.
    /// @param offset Byte offset.
    /// @return Aligned value.
    template <typename T>
    T Read(Bytes bytes, std::size_t offset)
    {
        T value;
        std::memcpy(&value, bytes.data() + offset, sizeof(value));
        return value;
    }

    /// Writes an unaligned field.
    /// @tparam T Wire scalar.
    /// @param bytes Region with sufficient capacity.
    /// @param offset Byte offset.
    /// @param value Field to store.
    template <typename T>
    void Write(Output bytes, std::size_t offset, T value)
    {
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }

    /// @param next Incoming serial.
    /// @param last Most recently accepted serial.
    /// @return Whether next strictly follows last across wrap.
    constexpr bool IsNewer(std::uint32_t next, std::uint32_t last) noexcept
    {
        return next != last && next - last < 0x80000000u;
    }

    /// @param type Shots or World.
    /// @param data Remaining records including the sequence field.
    /// @return Validated first record length, zero if malformed.
    MULTIPLAYER_API std::size_t RecordSize(Kind type, Bytes data) noexcept;

    /// @param packet Complete datagram.
    /// @return Validated header or nothing for unknown or malformed traffic.
    MULTIPLAYER_API std::optional<Header> Decode(Bytes packet) noexcept;

    /// @param body Output of at least StateSize bytes.
    /// @param player Participant to transmit.
    /// @param receipts Receipts for the destination.
    MULTIPLAYER_API void EncodeState(Output body, const Player& player, Receipts receipts) noexcept;

    /// @param body Exactly StateSize bytes.
    /// @param player Destination for the validated sample.
    /// @param receipts Receipt fields.
    /// @return False if the sample has invalid geometry or flags.
    MULTIPLAYER_API bool DecodeState(Bytes body, Player& player, Receipts& receipts) noexcept;
}
