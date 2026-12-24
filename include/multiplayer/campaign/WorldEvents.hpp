#pragma once

#include <multiplayer/campaign/Actors.hpp>

namespace multiplayer::campaign
{
    /// Applies each authoritative death once through BLACK's normal death handler.
    class WorldEvents
    {
    public:
        /// @param service Active session.
        /// @param characters Actor ownership and lookup.
        WorldEvents(API& service, Actors& characters);
        /// @param hooks Hooks held until shutdown.
        /// @return False when death handling is unavailable.
        bool Install(foundry::HookGroup& hooks);
        /// @param local Latest local sample.
        void Update(const Player& local);

    private:
        /// Unaligned world record without the serial.
        using Record = std::array<std::uint8_t, 42>;
        /// @param key Name of the victim's spawn.
        /// @param noise Native noise class.
        /// @param part Hit part.
        /// @param direction Incoming ray.
        /// @param damage Fatal hit.
        void Send(Identity key, unsigned noise, unsigned part, const black::Vector4& direction, float damage);
        /// @param record Validated host world event.
        /// @param world Live mission.
        void Apply(const Record& record, black::World& world);

        API& network;                          ///< Reliable event transport.
        Actors& actors;                        ///< Character ownership.
        foundry::GPointer<black::Vector4> ray; ///< Reusable aligned title argument.
        bool applying = false;                 ///< Reentry guard during native death playback.
    };
}
