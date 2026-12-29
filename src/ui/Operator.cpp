#include <multiplayer/ui/LobbyScene.hpp>

#include <multiplayer/ui/Lobby.hpp>

#include <foundry/black/Black.hpp>

#include <algorithm>
#include <bit>

namespace multiplayer::ui
{
    namespace
    {
        /// Short mission names indexed by disc ID. The title skips resource two.
        constexpr std::array<const char*, 9> Missions = { "VEBLENSK", "TRENESKA", "", "NASZRAN FOUNDRY", "TIVLIZ", "NASZRAN TOWN", "VRATSKA", "GRAZNEI", "SPETRINIV" };
        constexpr std::array<const char*, 4> Difficulties = { "EASY", "NORMAL", "HARD", "BLACK OPS" }; ///< Retail difficulty order.
        constexpr std::array Actions = { Decision::Retry, Decision::Restart, Decision::Lobby };        ///< Choices available in play.
    }

    void LobbyScene::ShowOperator(LobbyPanel& panel) const
    {
        panel.Title = "SERVER CONTROL";
        panel.Status = "DEDICATED SERVER";
        panel.Details[0] = { "PLAYERS", std::to_string(std::popcount(room.Members)) };
        panel.Details[1] = { "MISSION", Missions[room.Control.Level] };
        panel.Details[2] = { "DIFFICULTY", Difficulties[room.Control.Difficulty] };
        if (!room.Control.Operator)
        {
            panel.Rows[0] = { "OPERATOR ACCESS REVOKED", {}, false };
            panel.Hint = "BACK TO RETURN";
        }
        else if (room.Control.Playing)
        {
            panel.Rows[0].Label = "RETRY CHECKPOINT";
            panel.Rows[1].Label = "RESTART MISSION";
            panel.Rows[2].Label = "RETURN TO LOBBY";
            panel.Hint = room.Control.Waiting ? "SQUAD DOWN   /   CHOOSE HOW TO CONTINUE" : "APPLIES TO THE ENTIRE SQUAD";
        }
        else
        {
            panel.Rows[0] = { "MISSION", Missions[level] };
            panel.Rows[1] = { "DIFFICULTY", Difficulties[difficulty] };
            panel.Rows[2].Label = "START MISSION";
            panel.Hint = "LEFT AND RIGHT TO CHANGE SELECTION";
        }
    }

    void LobbyScene::OperatorAction(int direction)
    {
        const auto control = lobby.Network.GetRoom().Control;
        if (!control.Operator || control != room.Control)
            return;
        if (!control.Playing && selected < 2)
        {
            if (!selected)
            {
                if (!black::Mission::Levels)
                    return;
                const auto order = std::span(black::Mission::Levels.Get(), black::Mission::Count);
                const auto current = std::ranges::find(order, level);
                if (current == order.end())
                    return;
                const auto next = (current - order.begin() + (direction < 0 ? order.size() - 1 : 1)) % order.size();
                if (order[next] < Missions.size())
                    level = order[next];
            }
            else
                difficulty = static_cast<std::uint8_t>((difficulty + (direction < 0 ? 3 : 1)) % Difficulties.size());
            error = {};
        }
        else if (!direction && selected < Actions.size())
        {
            const Order request = control.Playing ? Order{ Actions[selected] } : Order{ Decision::Start, level, difficulty };
            if (!lobby.Network.Request(request))
                error = "SERVER CONTROL UNAVAILABLE";
        }
        Refresh();
    }
}
