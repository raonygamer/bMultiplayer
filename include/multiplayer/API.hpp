#pragma once

#include <multiplayer/Export.hpp>
#include <multiplayer/protocol/Action.hpp>
#include <multiplayer/protocol/ItemInput.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

/// Campaign services used by the title and its multiplayer interface.
namespace multiplayer
{
    using SeatMask = std::uint16_t;                           ///< Membership and reliable recipients by route.
    inline constexpr std::uint8_t PlayerLimit = 8;            ///< Maximum humans on either type of server.
    inline constexpr std::uint8_t Capacity = PlayerLimit + 1; ///< Routes including a dedicated simulation at zero.
    inline constexpr std::uint8_t Unassigned = 15;            ///< Waiting for the host to assign a slot.
    static_assert(Capacity <= Unassigned && Capacity <= sizeof(SeatMask) * 8);
    inline constexpr std::uint16_t DefaultPort = 45410; ///< Shared TCP and UDP service port.
    using Vector = std::array<float, 3>;                ///< Three components in world coordinates.
    using ViewFrame = std::array<Vector, 4>;            ///< Right, up, forward and world-space eye.
    using Bytes = std::span<const std::uint8_t>;        ///< Borrowed data for this call.

    /// A server-owned record is independent of a network seat. Disconnected
    /// participants yield their records first when the room's history fills.
    struct Member
    {
        static constexpr std::size_t Limit = PlayerLimit * 8; ///< Active and recent players retained per room.
        std::uint32_t ID = 0;                                 ///< First admission, changes on record reuse.
        std::size_t Index = 0;                                ///< Private server index, never supplied on the wire.

        /// @param other Another record in the same room.
        /// @return Whether both identify the same admission history.
        bool operator==(const Member& other) const = default;
    };

    /// Local participation in a room.
    enum class Role : std::uint8_t
    {
        Offline,  ///< No socket open.
        Host,     ///< Slot zero, owns membership.
        Guest,    ///< Communicates only with the host.
        Discover, ///< Queries campaign hosts without joining.
    };

    /// One response to a discovery request.
    struct Offer
    {
        std::array<char, 16> Address = {}; ///< Numeric IPv4 host for Start.
        std::array<char, 64> Name = {};    ///< Room name, null terminated.
        std::uint16_t Port = 0;            ///< Server port.
        bool Full = false;                 ///< The host has no vacant slot.
        bool Different = false;            ///< The server uses a different retail release.
    };

    /// Why a guest has not been admitted. Denied credentials and removals stop automatic retries.
    enum class JoinError : std::uint8_t
    {
        None,           ///< No rejection or timeout.
        Full,           ///< No free player slots.
        Revision,       ///< Different retail executable.
        Protocol,       ///< Incompatible campaign packet revision.
        Runtime,        ///< Bootstrap, kernel, translator or runtime mismatch.
        Mods,           ///< Loaded mod identities or versions differ.
        Unanswered,     ///< No recent admission reply.
        Authentication, ///< Server key or private invitation could not be verified.
        Duplicate,      ///< This player key already has a seat.
        Kicked,         ///< Host ended this player's connection.
        Banned,         ///< Server has blocked this player key.
    };

    /// Only these mission decisions can be delegated to a remote operator.
    enum class Decision : std::uint8_t
    {
        Start = 1, ///< Select a mission and difficulty in the lobby.
        Retry,     ///< Continue at the current checkpoint.
        Restart,   ///< Restart the current mission.
        Lobby,     ///< Return everyone to the lobby.
    };

    /// A single request from an admitted operator.
    struct Order
    {
        Decision Action = Decision::Start; ///< Mission decision.
        std::uint8_t Level = 0;            ///< Disc resource for Start.
        std::uint8_t Difficulty = 0;       ///< Difficulty for Start.
    };

    /// Dedicated controls visible to one player.
    struct Administration
    {
        std::uint32_t Revision = 0;  ///< Current permission and mission generation, zero before handshake.
        std::uint8_t Level = 0;      ///< Selected mission.
        std::uint8_t Difficulty = 0; ///< Selected difficulty.
        bool Operator = false;       ///< This connection holds a grant.
        bool Playing = false;        ///< A mission is running.
        bool Waiting = false;        ///< The squad has fallen and an operator must decide.

        /// @param other Server status on the previous frame.
        /// @return Whether the displayed controls still reflect the server.
        bool operator==(const Administration& other) const noexcept = default;
    };

    /// Latest confirmed membership.
    struct Room
    {
        Role Mode = Role::Offline;         ///< Local role.
        std::uint8_t Local = Unassigned;   ///< Routing address. Zero belongs to the server.
        SeatMask Members = 0;              ///< One bit per connected slot.
        std::uint16_t Port = 0;            ///< Shared TCP and UDP port.
        bool Dedicated = false;            ///< Server runs without a local player.
        JoinError Error = JoinError::None; ///< Current guest admission issue.
        Administration Control;            ///< Per-connection permissions published by a dedicated server.

        /// @return Whether the guest must return to the lobby instead of retrying automatically.
        constexpr bool IsDenied() const noexcept
        {
            return Mode == Role::Guest && (Error == JoinError::Authentication || Error == JoinError::Duplicate ||
                                           Error == JoinError::Kicked || Error == JoinError::Banned);
        }

        /// @return True only on a dedicated simulation process.
        constexpr bool IsDedicatedServer() const noexcept
        {
            return Dedicated && Mode == Role::Host;
        }

        /// @return Playing seat, or Unassigned for a dedicated server or pending connection.
        constexpr std::uint8_t GetLocalPlayer() const noexcept
        {
            return IsDedicatedServer() ? Unassigned : Local;
        }

        /// @return First human route on this server.
        constexpr std::uint8_t FirstPlayer() const noexcept
        {
            return Dedicated ? 1 : 0;
        }

        /// @return Exclusive upper bound on routes that can be assigned in this room.
        constexpr std::uint8_t RouteLimit() const noexcept
        {
            return FirstPlayer() + PlayerLimit;
        }

        /// @return All playable routes, including vacant seats.
        constexpr SeatMask Playable() const noexcept
        {
            return ((1u << PlayerLimit) - 1) << FirstPlayer();
        }

        /// @return Connected humans other than the player host.
        constexpr SeatMask Guests() const noexcept
        {
            return Members & ~1u;
        }

        /// @return Whether any guest has joined the simulation.
        constexpr bool HasGuests() const noexcept
        {
            return Guests() != 0;
        }
    };

    /// Public part of the verified health and inventory records. Presentation only.
    struct Vitals
    {
        static constexpr unsigned Full = 63; ///< Six bits for health. The other two hold zero through three kits.

        std::uint8_t Value = 0; ///< Packed representation appended to each authoritative pose.

        /// @param fraction Health divided by the full pool for this difficulty.
        constexpr void SetHealth(float fraction) noexcept
        {
            unsigned fill = 0;
            if (fraction >= 1.f)
                fill = Full;
            else if (fraction > 0.f)
            {
                fill = static_cast<unsigned>(fraction * Full + .5f);
                if (!fill)
                    fill = 1;
            }
            Value = static_cast<std::uint8_t>((Value & ~Full) | fill);
        }

        /// @param kits Carried first aid, capped at the native three.
        constexpr void SetPacks(unsigned kits) noexcept
        {
            Value = static_cast<std::uint8_t>((Value & Full) | ((kits < 3 ? kits : 3) << 6));
        }

        /// @return Remaining health in units of 1 / Full.
        constexpr unsigned Health() const noexcept
        {
            return Value & Full;
        }

        /// @return Number of filled crosses.
        constexpr unsigned Packs() const noexcept
        {
            return Value >> 6;
        }
    };

    /// Sample of one participant, in the sender's campaign.
    struct Player
    {
        static constexpr std::uint8_t Crouched = 1;                                      ///< Lowered stance.
        static constexpr std::uint8_t Using = 2;                                         ///< Holding the interact action.
        static constexpr std::uint8_t Suppressed = 4;                                    ///< The active weapon has its suppressor fitted.
        static constexpr std::uint8_t Firing = 8;                                        ///< Display the current burst.
        static constexpr std::uint8_t Reloading = 16;                                    ///< Changing the magazine or feeding shells.
        static constexpr std::uint8_t Throwing = 32;                                     ///< Grenade animation.
        static constexpr std::uint8_t Striking = 64;                                     ///< Close attack animation.
        static constexpr std::uint8_t ImpactReports = 128;                               ///< Accept host-confirmed projectile impacts.
        static constexpr std::uint8_t Action = Firing | Reloading | Throwing | Striking; ///< Mutually exclusive visual requests.

        std::array<char, 64> Name = {}; ///< Null terminated nickname.
        std::uint8_t Playing = 0;       ///< Player control available.
        std::uint8_t Level = 0;         ///< Disc level.
        std::uint8_t Load = 0;          ///< Mission generation, including retries.
        std::uint8_t LoadLevel = 0;     ///< Most recent level loaded.
        std::uint8_t Stance = 0;        ///< Stance, interaction, suppressor, capabilities and at most one Action bit.
        std::uint8_t Unit = 0;          ///< Current streaming unit.
        std::uint8_t NextActive = 0;    ///< Adjacent buffer active.
        std::uint8_t Waiting = 0;       ///< Requested unit.
        std::uint8_t InMission = 0;     ///< Includes pause and cinematic states.
        std::uint8_t Ready = 0;         ///< Pose and mission fields available.
        std::uint8_t Difficulty = 0;    ///< Retail difficulty index.
        std::uint8_t Stage = 0;         ///< Starting stage.
        std::uint8_t Joining = 0;       ///< Mission catch-up phase.
        std::uint8_t Down = 0;          ///< Waiting for rescue.
        std::uint8_t Variant = 0;       ///< Weapon set.
        std::uint8_t BonusM16A2 = 0;    ///< Additional starting weapon in the retail loadout.
        std::uint8_t Weapon = 0;        ///< One-based weapon catalogue ID or zero if unknown.
        Vitals Gauge = {};              ///< Public health and first aid from the server.
        std::uint16_t SampleTime = 0;   ///< Server pose clock modulo 65536 ms for remote playback only.
        ViewFrame View = {};            ///< Right, up, forward and eye.
        Vector Feet = {};               ///< World position.
        Vector Movement = {};           ///< Horizontal movement direction.
        float Speed = 0;                ///< Metres per second.
        float Yaw = 0;                  ///< Heading in degrees.
        float Pitch = 0;                ///< Elevation in degrees.
    };

    /// Recent positions of a remote player, including samples received in a single tick.
    /// @note For a sequence in [First, End), use Points[sequence % Points.size()]. First
    ///       advances past gaps, respawns and changes of streaming unit.
    struct Path
    {
        std::array<Vector, 64> Points = {}; ///< Circular buffer in metres.
        std::uint64_t First = 0;            ///< First usable position.
        std::uint64_t End = 0;              ///< Sequence number to assign next.
    };

    /// Channel for native campaign replication.
    enum class Stream : std::uint8_t
    {
        Shots,   ///< Ordered, acknowledged shot records.
        World,   ///< Ordered, acknowledged world events.
        NPC,     ///< Latest host actor snapshot.
        Mission, ///< Complete host baseline, reassembled before delivery.
        Arms,    ///< Latest view-relative weapon and support-hand pose.
    };

    /// Campaign services owned by this mod.
    /// @note Use on the title thread or during mod startup and shutdown. Slots can be reused.
    class API
    {
    public:
        /// Opens a new room or starts joining a numeric IPv4 host.
        /// @param mode Host, Guest or Discover.
        /// @param address Host bind address, guest destination or discovery target.
        /// @param port Service port, zero for an ephemeral host port.
        /// @param name Local nickname, at most 63 bytes.
        /// @return False on invalid input, an active session or a socket error.
        virtual bool Start(Role mode, std::string_view address, std::uint16_t port, std::string_view name) = 0;

        /// Sends departure and releases all network state.
        virtual void Stop() noexcept = 0;

        /// @return Local role and current membership.
        virtual Room GetRoom() const noexcept = 0;
        /// @param request Restricted mission action with optional selection.
        /// @return Whether the local operator sent the request. The server validates it again.
        virtual bool Request(const Order& request) = 0;
        /// @return First differing installation component, borrowed until the next update.
        virtual std::string_view GetMismatch() const noexcept = 0;

        /// @param slot Logical route. Route zero always describes the server simulation.
        /// @return Latest sample, null if absent or stale. Valid until the next tick or Stop.
        virtual const Player* GetSample(std::uint8_t slot) const noexcept = 0;

        /// @param slot Playing seat.
        /// @return Current human sample, excluding any dedicated streaming anchor.
        const Player* GetPlayer(std::uint8_t slot) const noexcept
        {
            return slot < Capacity && (GetRoom().Members & (1u << slot)) ? GetSample(slot) : nullptr;
        }

        /// @param slot Remote participant.
        /// @return Readable steps until the next tick, null for local, absent or stale participants.
        virtual const Path* GetPath(std::uint8_t slot) const noexcept = 0;

        /// @param slot Lobby position.
        /// @return Age of the last position sample in milliseconds, or UINT64_MAX without one.
        virtual std::uint64_t GetSampleAge(std::uint8_t slot) const noexcept = 0;

        /// @param slot Lobby position.
        /// @return Session identity for this route. Zero if absent. Route zero identifies the server.
        virtual std::uint32_t GetParticipant(std::uint8_t slot) const noexcept = 0;

        /// @param slot Remote seat.
        /// @return Server record for personal gameplay data across reconnects. Always empty on guests.
        virtual Member GetMember(std::uint8_t slot) const noexcept = 0;

        /// @param slot Remote seat.
        /// @return Current server placement serial, zero before the host selects a spawn or on a guest.
        virtual std::uint32_t GetPlacement(std::uint8_t slot) const noexcept = 0;

        /// @param slot Remote seat.
        /// @return Current accepted input on the server, null for stale or inhibited controls.
        virtual const protocol::Controls* GetControls(std::uint8_t slot) const noexcept = 0;

        /// @param action Button pressed on this guest.
        /// @param weapon One-based equipped weapon for a trigger or reload, zero for other buttons.
        /// @return Whether this input went to the server.
        virtual bool RequestAction(protocol::Action action, std::uint8_t weapon = 0) = 0;

        /// @param slot Remote seat.
        /// @param action Button to consume once on the server.
        /// @param sampled Optional last validated look input preceding this edge.
        /// @return Whether there is a recent edge for this exact body and equipped weapon.
        virtual bool TakeAction(std::uint8_t slot, protocol::Action action, protocol::Controls* sampled = nullptr) noexcept = 0;

        /// @param input Guest interaction. The session supplies the current mission, placement and unit.
        /// @return Whether the guest submitted the command to its server.
        virtual bool RequestItem(protocol::ItemInput input) = 0;

        /// @param slot Admitted guest seat.
        /// @param input Next reliable command for the active body.
        /// @return Whether one was available on this server.
        virtual bool TakeItem(std::uint8_t slot, protocol::ItemInput& input) noexcept = 0;

        /// @param slot Deployed guest.
        /// @param health Server balance. A fatal hit closes movement and action gates until the next deployment.
        virtual void SetHealth(std::uint8_t slot, float health) noexcept = 0;

        /// @param slot Downed guest.
        /// @param helper Server-confirmed rescuer.
        /// @param checkpoint Whether mission progress authorized this recovery.
        virtual void AllowRevival(std::uint8_t slot, std::uint8_t helper, bool checkpoint) noexcept = 0;

        /// Publishes a replacement host value. Guests receive a baseline on join and changes over TCP.
        /// @param channel Reserved campaign channel.
        /// @param data Up to 256 bytes, empty to withdraw.
        /// @return False outside the host or for an invalid channel or size.
        virtual bool Publish(std::uint32_t channel, Bytes data) noexcept = 0;

        /// @param channel Application identifier.
        /// @return Latest host value until the next tick, Publish or Stop. Empty if stale or absent.
        virtual Bytes GetValue(std::uint32_t channel) const noexcept = 0;

        /// Queues one campaign record or replaces a host snapshot.
        /// @param slot Destination participant.
        /// @param stream Campaign wire format.
        /// @param data Record without its sequence, NPC rows or mission baseline.
        /// @return False if disconnected, invalid or full.
        virtual bool Send(std::uint8_t slot, Stream stream, Bytes data) = 0;

        /// Takes the next received campaign record.
        /// @param slot Source participant.
        /// @param stream Campaign wire format.
        /// @param output Caller buffer. Too small leaves the record pending.
        /// @return Required bytes or zero if none.
        virtual std::size_t Receive(std::uint8_t slot, Stream stream, std::span<std::uint8_t> output) noexcept = 0;

        /// @return Discovered rooms until the next tick or Stop. Copy the selected offer before joining.
        virtual std::span<const Offer> GetOffers() const noexcept = 0;

    protected:
        /// Only the owning mod can destroy the service.
        ~API() = default;
    };
}
