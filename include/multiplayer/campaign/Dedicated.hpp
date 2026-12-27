#pragma once

#include <multiplayer/API.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/Physics.hpp>

namespace multiplayer::campaign
{
    /// Owns the retail simulation on a server that has no playing seat.
    class Dedicated
    {
    public:
        /// @param level Retail disc resource ID.
        /// @param difficulty Retail difficulty, zero to three.
        Dedicated(unsigned level, unsigned difficulty);

        /// Restores borrowed title flags if the server leaves during a mission.
        ~Dedicated();

        /// @param network Current server and admitted guests.
        /// @param local Simulation sample to remove local interaction from.
        /// @param now Monotonic milliseconds.
        void Update(const API& network, Player& local, std::uint64_t now);

    private:
        /// @param game Active game instance.
        /// @return Whether the boot and profile checks are complete.
        bool Prepare(black::Game& game) const;
        /// @param game Active game instance.
        /// @param now Monotonic milliseconds.
        void Launch(black::Game& game, std::uint64_t now);
        /// @param world Server world with a resident streaming unit.
        /// @param player Human operating in that unit.
        void Follow(black::World& world, const Player& player);

        std::uint8_t level = 0;                    ///< Configured resource ID.
        std::uint8_t difficulty = 0;               ///< Server difficulty.
        std::uint8_t load = 0;                     ///< Active world generation.
        std::uint8_t invulnerable = 0;             ///< Native state before taking control.
        std::uint64_t nextLaunch = 0;              ///< Debounce asynchronous mission launches.
        std::uint64_t defeated = 0;                ///< First tick with all admitted humans down.
        foundry::GPointer<black::World> active;    ///< World whose player is a streaming anchor.
        foundry::GPointer<black::Vector4> landing; ///< Reusable guest-space placement argument.
    };
}
