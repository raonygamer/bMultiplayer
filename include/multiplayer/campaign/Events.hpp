#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::campaign
{
    /// Reliable BKCO world operations.
    enum class Operation : std::uint8_t
    {
        Death = 1,  ///< Host-confirmed death.
        Prop,       ///< Destroyed scenery.
        Projectile, ///< Launched grenade or rocket.
        Melee,      ///< Strike against an enemy or another player.
        Flow,       ///< Mission outcome.
        Objective,  ///< Secondary objective collected.
        Crossing,   ///< Guest step through a shared one-shot area.
        Impact,     ///< Host decision for one launch. Only sent to peers advertising ImpactReports.
        Item,       ///< Host-arbitrated pickup and drop requests.
        Revive,     ///< Server grants one recovery to a downed player.
        Wound,      ///< Server health ceiling and confirmed bullet damage for one guest.
        Treat,      ///< Guest spent one carried health kit.
    };

    /// A record after transport sequence removal. The first four bytes are reserved for the in-band receipt.
    struct MULTIPLAYER_API Event
    {
        static constexpr std::uint8_t Hit = 1;     ///< Death includes the killing hit and its sound class.
        static constexpr std::uint8_t Credit = 2;  ///< The recipient owns this kill.
        static constexpr std::uint8_t Stamped = 4; ///< Death includes the recipient's mission generation and kill category.
        static constexpr std::size_t Short = 42;   ///< Common size without the projectile extension.
        std::array<std::uint8_t, 134> Data = {};   ///< Unaligned wire fields.

        /// @param kind Operation to construct.
        explicit Event(Operation kind = Operation::Death) noexcept;

        /// @return Operation carried by a validated record.
        Operation Type() const noexcept;

        /// @param slot Destination participant.
        /// @param load Destination's current mission generation.
        void Address(std::uint8_t slot, std::uint8_t load) noexcept;

        /// @param load Receiver's current mission generation.
        /// @return Whether the operation is still valid for this attempt.
        bool Targets(std::uint8_t load) const noexcept;

        /// @param source Transport-assigned sender slot, zero for the server.
        /// @param receiver Local route.
        /// @return Whether this route can originate the operation and claim its actor.
        bool Authorized(std::uint8_t source, std::uint8_t receiver) const noexcept;

        /// @param generation Occupant of the target spawn at the time of a death or strike.
        void SetGeneration(std::uint8_t generation) noexcept
        {
            Data[20] = static_cast<std::uint8_t>((Data[20] & (Hit | Credit | Stamped)) | (generation << 3));
        }

        /// @return Victim generation from the unused five upper flag bits.
        std::uint8_t GetGeneration() const noexcept
        {
            return Data[20] >> 3;
        }

        /// @return Original participant, preserved by host forwarding.
        std::uint8_t Actor() const noexcept;

        /// @return Script key.
        std::uint64_t ID() const noexcept;
    };

    /// Routes guest requests through slot zero and tags them with each recipient's current mission.
    class MULTIPLAYER_API Events
    {
    public:
        /// @param service Session used by the campaign.
        explicit Events(API& service);

        /// Retain the last confirmed host load while samples are missing.
        /// @param local Latest mission sample after baseline preparation.
        void Prepare(const Player& local);

        /// @param event Completed payload.
        /// @param relay Keeps the original actor on an accepted guest request.
        void Post(Event event, bool relay = false);

        /// @param slot Recipient of a targeted world update.
        /// @param event Change to deliver.
        /// @return True after the recipient's transmission queue accepts the event.
        bool SendTo(std::uint8_t slot, Event event);

        /// @param source Connected peer.
        /// @param local Live campaign sample.
        /// @param event Destination for a validated event.
        /// @return Whether a matching record was received.
        bool Take(std::uint8_t source, const Player& local, Event& event);

    private:
        API& network;                  ///< Room and peer queues.
        std::uint32_t participant = 0; ///< Session advertising shared area support.
        std::uint8_t load = 0;         ///< Local generation paired with the host's.
        std::uint8_t hostLoad = 0;     ///< Host generation for durable guest actions.
        bool attached = false;         ///< Both loads were active in the same level.
        bool crossings = false;        ///< Host understands crossing records.
    };
}
