#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>
#include <multiplayer/protocol/AreaSequence.hpp>

#include <foundry/HookGroup.hpp>
#include <foundry/black/AreaTrigger.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/MissionObjects.hpp>

namespace multiplayer::campaign
{
    /// Captures host one-shot links so a late guest can catch up after a player has left a volume.
    class MULTIPLAYER_API AreaHistory
    {
    public:
        /// @param service Title-thread room shared with travel.
        explicit AreaHistory(API& service) noexcept;
        /// @param hooks Lifetime of the campaign hooks.
        /// @return Whether the area link dispatcher was bound.
        bool Install(foundry::HookGroup& hooks);
        /// @param area Armed type 11 one-shot area.
        /// @return Whether all its immediate links can follow a remote player.
        static bool Shared(const black::AreaTrigger& area);
        /// @param area Shared area touched by an authoritative movement step.
        /// @param actor Server character that crossed it.
        void Fire(black::GPointer<black::AreaTrigger> area, black::Character& actor);
        /// Drops local references and the previous host's running order.
        void Reset();
        /// @param objects Current script tables.
        /// @param world Ready level.
        /// @param host Host's current mission.
        void CatchUp(black::MissionObjects& objects, black::World& world, const Player& host);

    private:
        /// Index of one resident unit, rebuilt when BLACK replaces its trigger list.
        struct Index
        {
            foundry::GPointer<foundry::GPointer<black::AreaTrigger>> Table = {};                         ///< Borrowed from the active unit.
            std::array<foundry::GPointer<black::AreaTrigger>, protocol::AreaSequence::Limit> Areas = {}; ///< Sorted by script key.
            std::size_t Count = 0;                                                                       ///< Shared areas in the current index.
            protocol::AreaSequence Sequence;                                                             ///< Local history or applied prefix from the host.
            std::size_t Applied = 0;                                                                     ///< Number of populated entries.

            /// @param objects Current script tables.
            /// @param slot Active unit.
            /// @param host Owner of this campaign.
            /// @return Whether this index belongs to the loaded unit.
            bool Match(const black::MissionObjects& objects, const black::UnitSlot& slot, const Player& host);
        };

        /// @param area One-shot script about to invoke its links on the host.
        void Record(const black::AreaTrigger& area);
        API& network;                    ///< Campaign transport.
        std::array<Index, 2> units = {}; ///< Retained only for the current mission.
    };
}
