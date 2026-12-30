#pragma once

#include <multiplayer/campaign/Stock.hpp>
#include <multiplayer/campaign/WeaponClips.hpp>

#include <optional>

namespace multiplayer::campaign
{
    /// The server owns each transfer point and the recovery after it. All times pause with the mission.
    class MULTIPLAYER_API Reload
    {
    public:
        /// @param weapon Zero-based definition selected by the simulation.
        /// @param pool Reserve shared by all weapons using this ammunition.
        /// @param capacity Magazine size from the server database.
        /// @param actions Immutable mounted actions.
        /// @param now Server time in milliseconds.
        /// @param shotInterval Server firing interval for a launcher with an embedded reload. Omit for a separate reload.
        /// @return Whether a usable action began.
        bool Begin(unsigned weapon, unsigned pool, unsigned capacity, const WeaponClips& actions, std::uint64_t now, std::optional<float> shotInterval = {}) noexcept;

        /// @param stock Inventory of the same participant.
        /// @param now Current simulation time in milliseconds.
        /// @return Number of rounds transferred since the previous tick.
        unsigned Step(Stock& stock, std::uint64_t now) noexcept;

        /// Finish the current shell and close the action, even if more shells could fit.
        void Interrupt() noexcept;

        /// @return Whether the owner is still handling the weapon.
        bool Active() const noexcept
        {
            return end != 0.;
        }

        /// @param id Zero-based weapon definition.
        /// @return Whether this reload holds the given weapon.
        bool Uses(unsigned id) const noexcept
        {
            return Active() && gun == id;
        }

    private:
        unsigned gun = 0;         ///< Definition, independent of slot changes.
        unsigned ammo = 0;        ///< Reserve pool.
        unsigned limit = 0;       ///< Maximum rounds.
        double transfer = 0.;     ///< Next insertion in simulation milliseconds.
        double end = 0.;          ///< Recovery deadline, zero when idle.
        double period = 0.;       ///< One shell cycle, zero for a single magazine event.
        bool interrupted = false; ///< Close after the current shell.
    };
}
