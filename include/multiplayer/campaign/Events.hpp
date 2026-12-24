#pragma once

#include <multiplayer/protocol/Packet.hpp>

namespace multiplayer::campaign
{
    /// Reliable BKCO world operations.
    enum class Operation : std::uint8_t
    {
        Death = 1,  ///< Host-confirmed death.
        Prop,       ///< Destroyed scenery.
        Projectile, ///< Launched grenade or rocket.
        Melee,      ///< Guest strike.
        Flow,       ///< Mission outcome.
        Objective,  ///< Secondary objective collected.
    };

    /// A record after transport sequence removal. The first four bytes are reserved for the in-band receipt.
    struct Event
    {
        static constexpr std::size_t Short = 42; ///< Common size without the projectile extension.
        std::array<std::uint8_t, 134> Data = {}; ///< Unaligned wire fields.

        /// @param kind Operation to construct.
        explicit Event(Operation kind = Operation::Death) noexcept;

        /// @return Operation carried by a validated record.
        Operation Type() const noexcept;

        /// @return Original participant, preserved by host forwarding.
        std::uint8_t Actor() const noexcept;

        /// @return Script key.
        std::uint64_t ID() const noexcept;
    };

    /// Routes guest requests through slot zero and tags them with each recipient's current mission.
    class Events
    {
    public:
        /// @param service Session used by the campaign.
        explicit Events(API& service);

        /// @param event Completed payload.
        /// @param relay Keeps the original actor on an accepted guest request.
        void Post(Event event, bool relay = false);

        /// @param slot Recipient of a scenery update.
        /// @param event Change to deliver.
        /// @return True after the recipient's transmission queue accepts the event.
        bool SendProp(std::uint8_t slot, Event event);

        /// @param source Connected peer.
        /// @param local Live campaign sample.
        /// @param event Destination for a validated event.
        /// @return Whether a matching record was received.
        bool Take(std::uint8_t source, const Player& local, Event& event);

    private:
        API& network; ///< Room and peer queues.
    };
}
