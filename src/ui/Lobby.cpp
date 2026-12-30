#include <multiplayer/ui/Lobby.hpp>

#include <multiplayer/campaign/Pause.hpp>
#include <multiplayer/ui/Callsigns.hpp>
#include <multiplayer/ui/LobbyScene.hpp>

#include <foundry/Runtime.hpp>
#include <foundry/game/NameHash.hpp>
#include <foundry/ui/options/NativeOption.hpp>
#include <foundry/ui/screens/MissionFailedScene.hpp>
#include <foundry/ui/screens/MissionSelectScene.hpp>
#include <foundry/ui/screens/PauseMenuScene.hpp>

#include <algorithm>

namespace multiplayer::ui
{
    using namespace foundry::ui::screens;

    std::string_view Admission(JoinError error) noexcept
    {
        switch (error)
        {
        case JoinError::Full:
            return "SERVER FULL";
        case JoinError::Revision:
            return "DIFFERENT REGION";
        case JoinError::Protocol:
            return "DIFFERENT PROTOCOL";
        case JoinError::Runtime:
            return "DIFFERENT RUNTIME";
        case JoinError::Mods:
            return "DIFFERENT MODS";
        case JoinError::Unanswered:
            return "NO RESPONSE";
        case JoinError::Authentication:
            return "CHECK THE SERVER LINK OR INVITE";
        case JoinError::Duplicate:
            return "THIS PLAYER IS ALREADY CONNECTED";
        case JoinError::Kicked:
            return "REMOVED BY HOST";
        case JoinError::Banned:
            return "BANNED BY HOST";
        case JoinError::None:
            return "CONNECTING";
        }
        return {};
    }

    Lobby::Lobby(session::Session& service, campaign::Life& life, campaign::RoomSettings& settings, RadioControl& radio, ScreenShare& share) :
        Settings(settings),
        Network(service),
        Radio(radio),
        Share(share),
        Chat(service)
    {
        const auto control = [this](black::FrontEnd& front)
        {
            auto* shown = foundry::GetRuntime().GetPages().Shown();
            if (!shown || !front.GetRequested().empty() || !Network.GetRoom().Control.Operator)
                return false;
            Return = front.GetPage();
            return shown->Follow(std::make_unique<LobbyScene>(*this, LobbyPage::Operator));
        };
        Title = foundry::GetRuntime().GetEvents().Subscribe<TitleMenuBuilding>([this](TitleMenuBuilding& menu)
        {
            auto* original = menu.Find(menu.Set == TitleMenuSet::Continue ? "continue-mission" : "start-mission");
            const auto* destination = original ? std::get_if<OpenPage>(&original->Action) : nullptr;
            if (!destination)
                return;
            Mission = destination->Page;
            // A session can already exist at profile selection or when the
            // host backs out of the mission list. Keep the idle film from
            // taking over while guests wait for the host's first load.
            const auto role = Network.GetRoom().Mode;
            returning = role == Role::Host || role == Role::Guest;
            original->Action = MenuCallback([this](black::FrontEnd& frontEnd)
            {
                Network.Stop();
                return frontEnd.Open(Mission);
            });
            MenuButton button = { "multiplayer", MenuLabel::Literal("MULTIPLAYER"), MenuCallback([this](black::FrontEnd& frontEnd)
            {
                return Open(frontEnd);
            }) };
            menu.Buttons.insert(menu.Buttons.begin() + (original - menu.Buttons.data() + 1), std::move(button));
        });
        Pause = foundry::GetRuntime().GetEvents().Subscribe<PauseMenuBuilding>([this, &life, control](PauseMenuBuilding& menu)
        {
            const auto room = Network.GetRoom();
            if (room.Local >= Capacity)
                return;
            const auto add = [&](std::string_view id, std::string_view label, LobbyPage page)
            {
                MenuButton button = { std::string(id), MenuLabel::Literal(std::string(label)), MenuCallback([this, page](black::FrontEnd& front)
                {
                    auto* shown = foundry::GetRuntime().GetPages().Shown();
                    const auto current = Network.GetRoom();
                    if (current.GetLocalPlayer() >= Capacity || (page == LobbyPage::Rules && current.Mode != Role::Host))
                        return false;
                    return front.GetRequested().empty() && shown && shown->Follow(std::make_unique<LobbyScene>(*this, page));
                }) };
                menu.Buttons.insert(std::ranges::find(menu.Buttons, "quit", &MenuButton::ID), std::move(button));
            };
            if (room.Mode == Role::Host)
            {
                const auto* game = black::Game::Get();
                if (!room.IsDedicatedServer() && game && !game->Paused && (!game->PauseRequest || game->ShowPause))
                {
                    MenuButton suspend = { "bmultiplayer-pause", MenuLabel::Text("bmultiplayer/pause_game"), MenuCallback([this](black::FrontEnd& front)
                    {
                        if (!front.GetRequested().empty() || !campaign::Pause::Suspend(Network.GetRoom()))
                            return false;
                        // Rebuild without PAUSE GAME and focus the native Continue action.
                        return front.Open(PauseMenuScene::Movie);
                    }) };
                    const auto resume = std::ranges::find(menu.Buttons, "continue", &MenuButton::ID);
                    menu.Buttons.insert(resume == menu.Buttons.end() ? resume : resume + 1, std::move(suspend));
                }
                add("bmultiplayer-rules", "SERVER RULES", LobbyPage::Rules);
            }
            add("bmultiplayer-players", "MANAGE SQUAD", LobbyPage::Players);
            auto restart = std::ranges::find(menu.Buttons, "restart-mission", &MenuButton::ID);
            if (room.Mode == Role::Guest && restart != menu.Buttons.end())
                restart = menu.Buttons.erase(restart);
            if (room.Control.Operator)
                restart = menu.Buttons.insert(restart, MenuButton{ "bmultiplayer-operator", MenuLabel::Literal("SERVER CONTROL"), MenuCallback(control) });
            if (!life.CanRegroup())
                return;
            MenuButton button = { "bmultiplayer-regroup", MenuLabel::Literal("REGROUP"), MenuCallback([&life](black::FrontEnd& front)
            {
                if (!front.GetRequested().empty() || !foundry::ui::options::NativeOption::Queue("ClosePauseMenu"))
                    return false;
                life.Regroup();
                return true;
            }) };
            menu.Buttons.insert(restart, std::move(button));
        });
        Failure = foundry::GetRuntime().GetEvents().Subscribe<MissionFailedBuilding>([this, control](MissionFailedBuilding& menu)
        {
            const auto room = Network.GetRoom();
            if (room.Mode != Role::Guest || room.Local >= Capacity || !Network.GetSample(0))
                return;
            std::erase_if(menu.Buttons, [](const MenuButton& button)
            {
                return button.ID == "restart-mission";
            });
            auto resume = std::ranges::find(menu.Buttons, "continue", &MenuButton::ID);
            if (resume != menu.Buttons.end())
            {
                resume->Label = MenuLabel::Literal("WAITING FOR HOST");
                resume->Action = {};
                menu.CanContinue = false;
            }
            menu.Focus = "quit";
            if (room.Control.Operator)
            {
                menu.Focus = "bmultiplayer-operator";
                menu.Buttons.insert(menu.Buttons.begin(), MenuButton{ menu.Focus, MenuLabel::Literal("SERVER CONTROL"), MenuCallback(control) });
            }
        });
    }

    bool Lobby::Open(black::FrontEnd& front)
    {
        auto* shown = foundry::GetRuntime().GetPages().Shown();
        if (!shown)
            return false;
        Return = front.GetPage();
        // The title has not filled FE_PLAYERNAME until the operator profile
        // page has been opened. Ask for the current slot on every fresh visit.
        using foundry::ui::options::NativeOption;
        const auto current = NativeOption("SetupOperatorProfileStrings").Call() ? Caption(NativeOption::Text(foundry::game::NameHash("FE_PLAYERNAME"))) : "PLAYER";
        if (Name.empty() || (!profile.empty() && profile != current))
            Name = current;
        profile = current;
        const auto role = Network.GetRoom().Mode;
        const auto page = role == Role::Host || role == Role::Guest ? LobbyPage::Room : LobbyPage::Main;
        return shown->Follow(std::make_unique<LobbyScene>(*this, page));
    }

    void Lobby::Update()
    {
        const auto role = Network.GetRoom().Mode;
        if (role != Role::Host && role != Role::Guest)
        {
            returning = false;
            return;
        }
        const auto* game = black::Game::Get();
        if (!game || game->Next)
            return;
        if (game->IsInMission())
        {
            returning = true;
            return;
        }
        if (!returning || !game->IsInFrontEnd())
            return;
        auto* front = black::FrontEnd::Get();
        if (!front || !front->Ready || front->PageState != black::FrontEnd::RunningPage || !front->GetRequested().empty() || front->Leaving)
            return;
        const auto page = front->GetPage();
        if (black::FrontEnd::SamePage(page, MissionSelectScene::Movie))
        {
            // Let both profiles finish BLACK's results and save flow. Only the
            // host chooses a new mission when the selector finally appears.
            if (role == Role::Guest)
                front->Open(TitleMenuScene::ContinueMovie);
            else
                returning = false;
        }
        else if (black::FrontEnd::SamePage(page, TitleMenuScene::ContinueMovie) || black::FrontEnd::SamePage(page, TitleMenuScene::NewProfileMovie))
        {
            if (Open(*front))
                returning = false;
        }
    }
}
