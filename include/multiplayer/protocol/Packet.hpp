#pragma once

#include <multiplayer/Export.hpp>

#include <foundry/network/Transport.hpp>
#include <multiplayer/protocol/Admission.hpp>
#include <multiplayer/protocol/Control.hpp>
#include <multiplayer/protocol/Equipment.hpp>

#include <bit>
#include <cstring>
#include <optional>

/// Campaign replication. See licenses/ for the original campaign protocol notices.
namespace multiplayer::protocol
{
    static_assert(std::endian::native == std::endian::little && sizeof(float) == 4);
    inline constexpr std::size_t BatchLimit = 1170;                             ///< Original BKCO limit for reliable batches.
    inline constexpr std::size_t HeaderSize = 13;                               ///< Routing envelope.
    inline constexpr std::size_t RosterSize = Capacity * sizeof(std::uint32_t); ///< IDs by route, zero for unoccupied seats.
    inline constexpr std::size_t StateSize = 182;                               ///< Player, acknowledgements, server clock and squad gauge.
    inline constexpr std::size_t ArmsSize = 90;                                 ///< View axes, wrists, magazine and action time with campaign context.
    inline constexpr std::size_t ChunkSize = 1100;                              ///< Full mission fragment.
    inline constexpr std::size_t MissionLimit = 256 * 1024;                     ///< Maximum baseline.
    inline constexpr std::size_t NPCSize = 72;                                  ///< Single actor record.
    inline constexpr std::size_t NPCCount = 16;                                 ///< All native AI slots, even when there is no room for partners.
    /// One complete population including both headers fits the default UDP budget.
    inline constexpr std::size_t DatagramSize = HeaderSize + 8 + NPCSize * NPCCount;
    static_assert(DatagramSize >= BatchLimit && DatagramSize + foundry::network::PacketView::HeaderSize <= foundry::network::DatagramOptions{}.MaxPacketSize);
    inline constexpr std::size_t MaxValue = 256;                ///< Bytes per mod channel.
    inline constexpr std::uint32_t FlowChannel = 0x574F4C46;    ///< FLOW, last host decision keyed by mission and generation.
    inline constexpr std::uint32_t GrenadeChannel = 0x47524E44; ///< GRND, host grenade impact support.
    inline constexpr std::uint32_t LoadoutChannel = 0x52414547; ///< GEAR, weapons assigned to mission characters.
    inline constexpr std::uint32_t PauseChannel = 0x53554150;   ///< PAUS, host pause keyed to the current attempt.
    using Buffer = std::array<std::uint8_t, DatagramSize>;      ///< Reusable wire storage.
    using Output = std::span<std::uint8_t>;                     ///< Writable packet region.

    /// Reliable BKCO world operations.
    enum class Operation : std::uint8_t
    {
        Death = 1,  ///< Host-confirmed death.
        Prop,       ///< Condition of one persistent prop or component.
        Projectile, ///< Launched grenade or rocket.
        Motion,     ///< Server-owned rigid prop in a resident unit.
        Flow = 5,   ///< Mission outcome.
        Objective,  ///< Secondary objective collected.
        Script,     ///< Server activation of a resident mission link.
        Impact = 8, ///< Host decision for one launch. Only sent to peers advertising ImpactReports.
        Item,       ///< Host-arbitrated pickup and drop requests.
        Wound,      ///< Private, confirmed damage reaction. Health remains part of authoritative feedback.
    };

    /// The impact source occupies a route nibble. Two independent effect bits follow.
    struct ImpactFlags
    {
        static constexpr std::uint8_t Shooter = 15;   ///< Issuing route.
        static constexpr std::uint8_t Detonate = 16;  ///< Native contact detonated the projectile.
        static constexpr std::uint8_t Alternate = 32; ///< Use the second contact effect.

        /// @param flags Combined wire byte.
        /// @return Whether the route and effect bits are defined.
        static constexpr bool Valid(std::uint8_t flags) noexcept
        {
            return (flags & Shooter) < Capacity && !(flags & ~(Shooter | Detonate | Alternate));
        }
    };

    /// Campaign frame classes. bFoundry resolves the qualified name on the wire.
    enum class Kind : std::uint8_t
    {
        State,      ///< Participant sample.
        Shots,      ///< Trigger events.
        World,      ///< Reliable world events.
        NPC,        ///< Host actor samples.
        Mission,    ///< Host baseline fragment.
        Roster,     ///< Current session IDs.
        Value,      ///< Host-owned channel.
        Arms,       ///< First-person pose.
        Correction, ///< Server collider and command acknowledgement for the owner.
        Authority,  ///< Private operator grant and selected mission.
        Order,      ///< Restricted action under the current grant.
        Controls,   ///< Pad input and acknowledgements from a guest.
        Name,       ///< One reliable callsign per connection.
        Press,      ///< Guest button edge on the reliable connection.
        Equipment,  ///< Owner's server-confirmed inventory, never relayed.
        Item,       ///< Inventory command for the current body.
        Say,        ///< Reliable guest submission to the server.
        Chat,       ///< Reliable attributed delivery from the server.
        Radio,      ///< One attributed voice fragment or end of transmission.
        Share,      ///< Publication and receiver preferences.
        Playback,   ///< One shared playback frame from the selected publisher.
        Count,      ///< Number of registered types.
    };

    /// Routing information authenticated against the connection's assigned slot.
    struct Header
    {
        Kind Type;               ///< Inferred from the packet identifier.
        std::uint8_t Route;      ///< Destination in upper nibble, sender in lower.
        std::uint32_t Session;   ///< Sender incarnation.
        std::uint32_t Recipient; ///< Protects a newly reused slot against stale relays.
        std::uint32_t Sequence;  ///< Serial number.
    };

    /// Bind actor samples to the active level, streaming unit and both loads.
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

    /// @param type Expected frame layout.
    /// @param body Payload following the route.
    /// @return Whether counts, record boundaries and numbers agree.
    MULTIPLAYER_API bool Validate(Kind type, Bytes body) noexcept;

    /// @param kind Frame being sent or received.
    /// @return Required path. Only the most recent pose and population matter.
    constexpr foundry::network::Transport PathFor(Kind kind)
    {
        using foundry::network::Transport;
        return kind == Kind::State || kind == Kind::Controls || kind == Kind::Correction || kind == Kind::NPC || kind == Kind::Arms || kind == Kind::Radio || kind == Kind::Playback ? Transport::UDP : Transport::TCP;
    }

    /// Qualified identities shared by the frame specializations in Kind order.
    inline constexpr std::array<std::string_view, static_cast<std::size_t>(Kind::Count)> FrameNames = {
        "multiplayer:player",
        "multiplayer:shots",
        "multiplayer:world",
        "multiplayer:population",
        "multiplayer:mission",
        "multiplayer:roster",
        "multiplayer:value",
        "multiplayer:arms",
        "multiplayer:correction",
        "multiplayer:authority",
        "multiplayer:order",
        "multiplayer:controls",
        "multiplayer:name",
        "multiplayer:press",
        "multiplayer:equipment",
        "multiplayer:item",
        "multiplayer:say",
        "multiplayer:chat",
        "multiplayer:radio",
        "multiplayer:share",
        "multiplayer:playback",
    };

    /// Namespaced packet with a bounded payload. Outgoing frames borrow the session's scratch buffer.
    /// @tparam Type Gameplay frame format.
    template <Kind Type>
    class Frame final : public foundry::network::PacketOf<Frame<Type>, CampaignVersion>
    {
        Buffer storage; ///< Only used when receiving.

    public:
        static constexpr std::string_view Name = FrameNames[static_cast<std::size_t>(Type)]; ///< Stable packet identity.
        Header Routing = { Type, 0, 0, 0, 0 };                                               ///< Validated by the session before use.
        Bytes Payload;                                                                       ///< Borrowed until synchronous delivery or serialization returns.

        /// @param reader Bounded input after the packet header.
        /// @return False for a malformed or incomplete payload.
        bool ReadPayload(foundry::network::Packet::Reader& reader) override
        {
            if (!reader.Read(Routing.Route) || !reader.Read(Routing.Session) || !reader.Read(Routing.Recipient) ||
                !reader.Read(Routing.Sequence) || !Routing.Session || !Routing.Recipient || reader.GetRemaining() > DatagramSize - HeaderSize)
                return false;
            const auto bytes = Output(storage).first(reader.GetRemaining());
            Payload = bytes;
            return reader.ReadBytes(bytes) && Validate(Type, Payload);
        }

        /// @param writer Output bounded by the chosen transport.
        /// @return Whether the entire payload fit.
        bool WritePayload(foundry::network::Packet::Writer& writer) const override
        {
            return writer.Write(Routing.Route) && writer.Write(Routing.Session) && writer.Write(Routing.Recipient) &&
                   writer.Write(Routing.Sequence) && writer.WriteBytes(Payload);
        }
    };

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
