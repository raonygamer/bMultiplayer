#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Rally.hpp>
#include <multiplayer/campaign/Recovery.hpp>
#include <multiplayer/campaign/RegroupHold.hpp>
#include <multiplayer/campaign/Rescue.hpp>
#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/campaign/Spectator.hpp>
#include <multiplayer/protocol/Control.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/Physics.hpp>
#include <foundry/input/controls/ModAction.hpp>

namespace multiplayer::campaign
{
    /// Keeps the mission running through a player's fall and restores control on revival.
    class MULTIPLAYER_API Life
    {
    public:
        /// @param service Current party.
        /// @param travel Movement and regrouping at unit boundaries.
        /// @param settings Current server rules.
        /// @param actors Watched teammates' interpolated poses.
        /// @param sight Shared world queries for camera clearance.
        Life(API& service, Travel& travel, const RoomSettings& settings, const Actors& actors, Sightline& sight);
        /// @param update Latest ordered health and landing from the server.
        /// @param local Guest sample updated before applying the server position.
        void Apply(const protocol::Feedback& update, Player& local);

        /// @param hooks Lifetime of the campaign hooks.
        /// @return Whether the native controller functions are present.
        bool Install(foundry::HookGroup& hooks);

        /// @param local Current sample.
        /// @param now Monotonic milliseconds.
        /// @param allowView Whether spectator controls are available.
        void Update(const Player& local, std::uint64_t now, bool allowView);

        /// @return Collision and occupancy checks for authoritative placements.
        Rally& Landings() noexcept
        {
            return rally;
        }

        /// @return Whether a living teammate can be reached in the same unit.
        bool CanRegroup() const;

        /// @return Server delay in milliseconds, disabled before admission.
        std::uint16_t Delay() const noexcept;

        /// @param pad Outgoing guest intent. The server measures the hold itself.
        void ApplyInput(protocol::Controls& pad) const noexcept;

        /// @return Fraction of the current regroup delay.
        float RegroupProgress() const noexcept
        {
            return shortcut.Progress();
        }

        /// Request a safe regroup when the pause menu closes.
        void Regroup() noexcept
        {
            regroup = true;
        }

        /// @return Whether a native failure request belongs to a recoverable player death.
        bool Holding() const;

        /// @return Participant being watched after the fall.
        std::uint8_t Watching() const noexcept;

        /// @return Spectator camera and controls for the presentation pass.
        const Spectator& GetSpectator() const noexcept
        {
            return spectator;
        }

        /// @return Completion fraction for the current rescue.
        float Progress() const noexcept;

    private:
        /// @param level Current level.
        /// @return True while a teammate is active or entering the mission.
        bool HasSupport(std::uint8_t level) const;

        /// @param world Active mission.
        /// @param game Active state.
        /// @param helper Teammate for a local host landing. A guest receives the server's landing directly.
        /// @param checkpoint Require a valid landing before leaving the fall controller.
        /// @param points Server-selected HP for this revival, including any damage since placement.
        /// @return Whether the player could be revived here.
        bool Revive(black::World& world, black::Game& game, const Player* helper, bool checkpoint, float points);

        /// @param enabled Whether the local player has control this frame.
        /// @param now Monotonic milliseconds.
        /// @return Whether the host player may regroup now.
        bool PollRegroup(bool enabled, std::uint64_t now);

        /// Clears state on leaving a mission or disconnecting.
        void Reset();

        std::array<std::uint32_t, Capacity> support = {}; ///< Last confirmed living occupant of each seat.
        Recovery recovery;                                ///< Independent server rescue timers, including on a dedicated server.
        API& network;                                     ///< Party and samples.
        const RoomSettings& rules;                        ///< Regroup policy and revival health.
        foundry::input::ModAction binding;                ///< Rebindable quick regroup action.
        RegroupHold shortcut;                             ///< Current keyboard or controller hold.
        Spectator spectator;                              ///< Camera during the down state.
        std::array<Rescue, Capacity> rescues = {};        ///< Independent Interact holds, keyed by seat and participant.
        std::array<std::uint32_t, 2> name = {};           ///< Script identity before the death callback clears it.
        Rally rally;                                      ///< Positions for initial joins and recovery.
        std::uint64_t landingAt = 0;                      ///< Earliest retry after a blocked checkpoint.
        std::uint64_t downAt = 0;                         ///< Start of the fall in milliseconds.
        float health = 0;                                 ///< Highest observed health in this mission.
        unsigned completed = 0;                           ///< Completed objective count on death.
        std::uint8_t unit = 0;                            ///< Unit on death.
        std::uint8_t load = 0;                            ///< Local mission generation.
        std::uint8_t menuSerial = 0;                      ///< Pause menu serial repeated in subsequent inputs.
        bool holding = false;                             ///< Shortcut is currently down.
        bool regroup = false;                             ///< Manual request from the pause menu.
        bool down = false;                                ///< Waiting for assistance.
        bool supported = false;                           ///< A partner was present during this load.
    };
}
