#pragma once

#include <array>
#include <cstdint>
#include <span>
#include <string_view>

#if defined(_WIN32)
#if defined(MULTIPLAYER_BUILD)
#define MULTIPLAYER_API __declspec(dllexport)
#else
#define MULTIPLAYER_API __declspec(dllimport)
#endif
#else
#define MULTIPLAYER_API __attribute__((visibility("default")))
#endif

/// Campaign networking shared with native bFoundry mods.
namespace multiplayer
{
    inline constexpr std::uint32_t ABIVersion = 6;      ///< Revision of this SDK.
    inline constexpr std::uint8_t Capacity = 8;         ///< Host and up to seven guests.
    inline constexpr std::uint8_t Unassigned = 15;      ///< Waiting for the host to assign a slot.
    inline constexpr std::uint16_t DefaultPort = 45410; ///< Campaign UDP service.
    using Vector = std::array<float, 3>;                ///< Three components in world coordinates.
    using Bytes = std::span<const std::uint8_t>;        ///< Borrowed data for this call.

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
        std::uint16_t Port = 0;            ///< UDP port to join.
        bool Full = false;                 ///< The host has no vacant slot.
        bool Different = false;            ///< The server uses a different retail release.
    };

    /// Why a guest has not been admitted. Attempts continue until the player leaves.
    enum class JoinError : std::uint8_t
    {
        None,       ///< No rejection or timeout.
        Full,       ///< No free player slots.
        Revision,   ///< Different retail executable.
        Unanswered, ///< No recent admission reply.
    };

    /// Latest confirmed membership.
    struct Room
    {
        Role Mode = Role::Offline;         ///< Local role.
        std::uint8_t Local = Unassigned;   ///< Slot to use for this instance.
        std::uint8_t Members = 0;          ///< One bit per connected slot.
        std::uint16_t Port = 0;            ///< Bound UDP port.
        JoinError Error = JoinError::None; ///< Current guest admission issue.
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

        std::array<char, 64> Name = {};  ///< Null terminated nickname.
        std::uint8_t Playing = 0;        ///< Player control available.
        std::uint8_t Level = 0;          ///< Disc level.
        std::uint8_t Load = 0;           ///< Mission generation, including retries.
        std::uint8_t LoadLevel = 0;      ///< Most recent level loaded.
        std::uint8_t Stance = 0;         ///< Stance, interaction, suppressor, capabilities and at most one Action bit.
        std::uint8_t Unit = 0;           ///< Current streaming unit.
        std::uint8_t NextActive = 0;     ///< Adjacent buffer active.
        std::uint8_t Waiting = 0;        ///< Requested unit.
        std::uint8_t InMission = 0;      ///< Includes pause and cinematic states.
        std::uint8_t Ready = 0;          ///< Pose and mission fields available.
        std::uint8_t Difficulty = 0;     ///< Retail difficulty index.
        std::uint8_t Stage = 0;          ///< Starting stage.
        std::uint8_t Joining = 0;        ///< Mission catch-up phase.
        std::uint8_t Down = 0;           ///< Waiting for rescue.
        std::uint8_t Variant = 0;        ///< Weapon set.
        std::uint8_t BonusM16A2 = 0;     ///< Additional starting weapon in the retail loadout.
        std::uint8_t Weapon = 0;         ///< One-based weapon catalogue ID or zero if unknown.
        std::array<Vector, 4> View = {}; ///< Right, up, forward and eye.
        Vector Feet = {};                ///< World position.
        Vector Movement = {};            ///< Horizontal movement direction.
        float Speed = 0;                 ///< Metres per second.
        float Yaw = 0;                   ///< Heading in degrees.
        float Pitch = 0;                 ///< Elevation in degrees.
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

    /// Services borrowed until the calling mod stops.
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

        /// @param slot Participant to inspect.
        /// @return Latest sample, null if absent or stale. Valid until the next tick or Stop.
        virtual const Player* GetPlayer(std::uint8_t slot) const noexcept = 0;

        /// @param slot Remote participant.
        /// @return Readable steps until the next tick, null for local, absent or stale participants.
        virtual const Path* GetPath(std::uint8_t slot) const noexcept = 0;

        /// @param slot Lobby position.
        /// @return Age of the last position sample in milliseconds, or UINT64_MAX without one.
        virtual std::uint64_t GetSampleAge(std::uint8_t slot) const noexcept = 0;

        /// @param slot Lobby position.
        /// @return Session ID for this occupant or zero when the slot is empty.
        virtual std::uint32_t GetParticipant(std::uint8_t slot) const noexcept = 0;

        /// Publishes a replacement host value. Guests receive it again on join and periodically.
        /// @param channel Nonzero application identifier. The campaign reserves 0x41524500 and
        ///                0x41524501 for unit scripts, 0x574F4C46 for mission flow and 0x43525353 for crossings.
        /// @param data Up to 256 bytes, empty to withdraw.
        /// @return False outside the host or if capacity is exhausted.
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

/// @param version SDK revision requested by a dependent mod.
/// @return Active title-thread service or null if incompatible or stopped.
extern "C" MULTIPLAYER_API multiplayer::API* MultiplayerQueryAPI(std::uint32_t version) noexcept;
