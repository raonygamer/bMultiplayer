#include <multiplayer/campaign/Dedicated.hpp>

#include <foundry/Logger.hpp>
#include <foundry/black/Black.hpp>

namespace multiplayer::campaign
{
    using foundry::Logger;

    bool Dedicated::Execute(black::Game& game, const ServerCommand& command, std::uint64_t now)
    {
        if (game.Next || leaving)
            return false;
        if (command.Type == CommandType::Start)
        {
            if (!game.IsInFrontEnd() || !schedule.Select(command.Level, command.Difficulty))
                return false;
            Logger::Info("multiplayer: queued level {} difficulty {}", schedule.GetLevel(), schedule.GetDifficulty());
            return true;
        }
        if (command.Type == CommandType::Lobby && game.IsInFrontEnd())
        {
            Leave(game, false);
            return true;
        }
        const auto* world = black::World::Get();
        if (!game.IsInMission() || !world || world->Transition || world->LoadState != black::UnitSlot::Ready ||
            now < nextLaunch || victory || (game.MissionState.Flags & 2) || game.MissionState.Phase.Get() == &game.Ending)
            return false;
        if (command.Type == CommandType::Lobby)
            Leave(game, false);
        else if (command.Type == CommandType::Retry || command.Type == CommandType::Restart)
            Launch(game, now, command.Type == CommandType::Retry);
        else
            return false;
        return true;
    }

    void Dedicated::Commands(black::Game& game, session::Session& network, std::uint64_t now)
    {
        if (now < nextConsole)
            return;
        nextConsole = now + 50;
        const auto line = console.Poll();
        if (line.empty())
            return;
        const auto command = ServerCommand::Parse(line);
        if (!command)
        {
            Logger::Warn("multiplayer: invalid server command, type help");
            return;
        }
        switch (command->Type)
        {
        case CommandType::Players:
            for (std::uint8_t slot = 1; slot < Capacity; ++slot)
                if (const auto* player = network.GetPlayer(slot))
                    Logger::Info("multiplayer: player {} {}{}", slot, player->Name.data(), network.IsOperator(slot) ? " OP" : "");
            break;
        case CommandType::Status:
            Logger::Info("multiplayer: server level {} difficulty {} queued {} in mission {} suspended {} waiting {}", schedule.GetLevel(), schedule.GetDifficulty(), schedule.IsQueued(), game.IsInMission(), held, decision);
            break;
        case CommandType::Grant:
        case CommandType::Revoke: {
            const auto slot = command->Slot;
            const bool grant = command->Type == CommandType::Grant;
            if (!network.SetOperator(slot, grant))
            {
                Logger::Warn("multiplayer: empty seat {}", slot);
                return;
            }
            Logger::Info("multiplayer: operator {} seat {}", grant ? "granted" : "revoked", slot);
            break;
        }
        case CommandType::Invite:
            if (const auto& invite = network.GetInvitation())
                platform::Console::Share(invite->Text());
            else
                Logger::Info("multiplayer: LAN servers use discovery");
            break;
        case CommandType::Ban:
        case CommandType::Kick: {
            const auto slot = command->Slot;
            const bool ban = command->Type == CommandType::Ban;
            if (!network.Remove(slot, network.GetParticipant(slot), ban))
                Logger::Warn("multiplayer: cannot remove seat {}, bans require a protected connection and a writable ban file", slot);
            else
                Logger::Info("multiplayer: {} seat {}", ban ? "banned" : "kicked", slot);
            break;
        }
        case CommandType::Bans:
            Logger::Info("multiplayer: {} banned keys", network.GetBans().size());
            for (const auto& player : network.GetBans())
                Logger::Info("multiplayer: banned key {} {}", player.Key.Text(), player.Name);
            break;
        case CommandType::Unban:
            if (!network.Unban(command->Key))
                Logger::Warn("multiplayer: no matching ban or cannot save ban list");
            else
                Logger::Info("multiplayer: ban removed");
            break;
        case CommandType::Help:
            Logger::Info("multiplayer: invite | kick <seat> | ban <seat> | bans | unban <key>");
            Logger::Info("multiplayer: players | status | op <seat> | deop <seat> | start [level [difficulty]] | retry | restart | lobby");
            break;
        default:
            if (!Execute(game, *command, now))
                Logger::Warn("multiplayer: server command unavailable in this state");
            else
                network.InvalidateOrders();
            break;
        }
    }
}
