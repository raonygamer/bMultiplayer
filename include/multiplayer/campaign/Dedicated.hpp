#pragma once

#include <multiplayer/campaign/MissionSchedule.hpp>
#include <multiplayer/campaign/ServerCommand.hpp>
#include <multiplayer/platform/Console.hpp>
#include <multiplayer/session/Session.hpp>

#include <foundry/black/Game.hpp>
#include <foundry/black/Physics.hpp>

namespace multiplayer::campaign
{
    /// Owns the retail simulation on a server that has no playing seat.
    class Dedicated
    {
    public:
        /// @param configuration Validated server policy.
        explicit Dedicated(ServerPolicy configuration);

        /// Restores borrowed title flags if the server leaves during a mission.
        ~Dedicated();

        /// @param network Current server and admitted guests.
        /// @param local Simulation sample to remove local interaction from.
        /// @param now Monotonic milliseconds.
        void Update(session::Session& network, Player& local, std::uint64_t now);

    private:
        /// @param game Active game instance.
        /// @return Whether the boot and profile checks are complete.
        bool Prepare(black::Game& game) const;
        /// @param game Active game instance.
        /// @param now Monotonic milliseconds.
        /// @param checkpoint Request the title's latest checkpoint if one exists.
        void Launch(black::Game& game, std::uint64_t now, bool checkpoint = false);
        /// @param game Active game instance.
        /// @param reset Re-arm automatic launch when an empty mission expires.
        void Leave(black::Game& game, bool reset);
        /// @param game Active game instance.
        /// @param hold Whether the server owns a pause request.
        void Suspend(black::Game& game, bool hold);
        /// @param game Active game instance.
        /// @param command Validated command.
        /// @param now Monotonic milliseconds.
        /// @return True if the game could accept the requested transition.
        bool Execute(black::Game& game, const ServerCommand& command, std::uint64_t now);
        /// @param game Active game instance.
        /// @param network Current player identities.
        /// @param now Monotonic milliseconds.
        void Commands(black::Game& game, session::Session& network, std::uint64_t now);
        /// @param world Server world with a resident streaming unit.
        /// @param player Human operating in that unit.
        void Follow(black::World& world, const Player& player);

        MissionSchedule schedule;  ///< Queue and server rules.
        platform::Console console; ///< Standard input for this process only.

        bool held = false;                         ///< Pause requested by the server.
        bool victory = false;                      ///< Consume each mission result once.
        bool decision = false;                     ///< Waiting for an operator after a wipe.
        bool leaving = false;                      ///< Retiring an attempt through BLACK's native quit handler.
        std::uint64_t nextConsole = 0;             ///< Local terminal polling deadline.
        std::uint8_t load = 0;                     ///< Active world generation.
        std::uint8_t invulnerable = 0;             ///< Native state before taking control.
        std::uint64_t nextLaunch = 0;              ///< Debounce asynchronous mission launches.
        std::uint64_t defeated = 0;                ///< First tick with all admitted humans down.
        foundry::GPointer<black::World> active;    ///< World whose player is a streaming anchor.
        foundry::GPointer<void> allocation;        ///< Base address of the aligned placement block.
        foundry::GPointer<black::Vector4> landing; ///< Reusable guest-space placement argument.
    };
}
