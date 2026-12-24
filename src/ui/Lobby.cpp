#include <multiplayer/ui/Lobby.hpp>

#include <foundry/Runtime.hpp>
#include <foundry/game/NameHash.hpp>
#include <foundry/ui/options/NativeOption.hpp>
#include <foundry/ui/screens/MissionFailedScene.hpp>
#include <foundry/ui/screens/MissionSelectScene.hpp>
#include <foundry/ui/screens/OptionsMenuScene.hpp>
#include <foundry/ui/screens/PauseMenuScene.hpp>

#include <algorithm>
#include <bit>
#include <charconv>
#include <format>

namespace multiplayer::ui
{
    using namespace foundry::ui::screens;
    using black::MenuInput;

    std::string_view Admission(JoinError error) noexcept
    {
        switch (error)
        {
        case JoinError::Full:
            return "SERVER FULL";
        case JoinError::Revision:
            return "DIFFERENT REGION";
        case JoinError::Unanswered:
            return "NO RESPONSE";
        case JoinError::None:
            return "CONNECTING";
        }
        return {};
    }

    Lobby::Lobby(API& service, campaign::Life& life) :
        Network(service)
    {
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
            MenuButton button{ "multiplayer", MenuLabel::Literal("MULTIPLAYER"), MenuCallback([this](black::FrontEnd& frontEnd)
            {
                return Open(frontEnd);
            }) };
            menu.Buttons.insert(menu.Buttons.begin() + (original - menu.Buttons.data() + 1), std::move(button));
        });
        Pause = foundry::GetRuntime().GetEvents().Subscribe<PauseMenuBuilding>([this, &life](PauseMenuBuilding& menu)
        {
            const auto room = Network.GetRoom();
            if (room.Local >= Capacity)
                return;
            auto restart = std::ranges::find(menu.Buttons, "restart-mission", &MenuButton::ID);
            if (room.Mode == Role::Guest && restart != menu.Buttons.end())
                restart = menu.Buttons.erase(restart);
            if (!life.CanRegroup())
                return;
            MenuButton button{ "bmultiplayer-regroup", MenuLabel::Literal("REGROUP"), MenuCallback([&life](black::FrontEnd& front)
            {
                if (!front.GetRequested().empty() || !foundry::ui::options::NativeOption::Queue("ClosePauseMenu"))
                    return false;
                life.Regroup();
                return true;
            }) };
            menu.Buttons.insert(restart, std::move(button));
        });
        Failure = foundry::GetRuntime().GetEvents().Subscribe<MissionFailedBuilding>([this](MissionFailedBuilding& menu)
        {
            const auto room = Network.GetRoom();
            if (room.Mode != Role::Guest || room.Local >= Capacity || !Network.GetPlayer(0))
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
        if (NativeOption("SetupOperatorProfileStrings").Call())
            Name = Caption(NativeOption::Text(foundry::game::NameHash("FE_PLAYERNAME")));
        else
            Name = "PLAYER";
        Error.clear();
        const auto role = Network.GetRoom().Mode;
        const auto page = role == Role::Host || role == Role::Guest ? LobbyScene::Page::Room : LobbyScene::Page::Main;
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

    MenuPageDesign LobbyScene::Design(const Lobby& state, Page destination)
    {
        constexpr std::array Titles = { "MULTIPLAYER", "LAN SERVERS", "DIRECT CONNECT", "CREATE SERVER", "MULTIPLAYER" };
        auto design = OptionsMenuScene::Design(foundry::ui::options::OptionMenus::Title, MenuLabel::Literal(Titles[static_cast<unsigned>(destination)]));
        design.Values = true;
        const auto add = [&](std::string name)
        {
            design.Rows.push_back(MenuLabel::Literal(std::move(name)));
        };
        switch (destination)
        {
        case Page::Main:
            add("CREATE SERVER");
            add("JOIN SERVER");
            add("DIRECT CONNECT");
            break;
        case Page::Browse:
            add("DIRECT CONNECT");
            add("REFRESH");
            for (const auto& offer : state.Network.GetOffers())
                add(Caption(offer.Name.data()));
            break;
        case Page::Direct:
        case Page::Host:
            if (destination == Page::Direct)
                add("ADDRESS");
            add("PORT");
            add(destination == Page::Host ? "CREATE" : "CONNECT");
            break;
        case Page::Room:
            // The host has four controls and eight seats. The read-only seats
            // cannot take focus to scroll the last player into view.
            design.RowPitch = 21.f;
            if (state.Network.GetRoom().Mode == Role::Host)
                add("SELECT MISSION");
            add("LEAVE SERVER");
            add("STATUS");
            add("PLAYERS");
            for (unsigned i = 0; i < Capacity; ++i)
                add(i ? std::format("PLAYER {}", i + 1) : "HOST");
            break;
        }
        return design;
    }

    LobbyScene::LobbyScene(Lobby& state, Page destination) :
        MenuPageScene(Design(state, destination)),
        lobby(state),
        current(destination)
    {
        if (destination == Page::Browse)
        {
            const auto list = lobby.Network.GetOffers();
            servers.assign(list.begin(), list.end());
        }
        Refresh();
    }

    void LobbyScene::Prepare(black::FrontEnd& frontEnd)
    {
        // Follow keeps the title movie alive, including its idle timer. The
        // title menu enables the demo again when it prepares its own page.
        frontEnd.AllowAttractMode = 0;
        MenuPageScene::Prepare(frontEnd);
    }

    bool LobbyScene::Open(Page target)
    {
        lobby.Error.clear();
        return Follow(std::make_unique<LobbyScene>(lobby, target));
    }

    bool LobbyScene::Connect(Role mode, std::string_view address)
    {
        std::uint16_t port = 0;
        const auto* end = lobby.Port.data() + lobby.Port.size();
        auto [last, error] = std::from_chars(lobby.Port.data(), end, port);
        if (lobby.Network.GetRoom().Mode == Role::Discover)
            lobby.Network.Stop();
        if (last != end || error != std::errc() || !port || !lobby.Network.Start(mode, address, port, lobby.Name))
        {
            lobby.Error = mode == Role::Host ? "CHECK PORT" : "CHECK ADDRESS";
            Refresh();
            return false;
        }
        return Open(mode == Role::Discover ? Page::Browse : Page::Room);
    }

    std::string* LobbyScene::Field()
    {
        if (current == Page::Direct && GetFocus() == 0)
            return &lobby.Address;
        if ((current == Page::Host && GetFocus() == 0) || (current == Page::Direct && GetFocus() == 1))
            return &lobby.Port;
        return nullptr;
    }

    void LobbyScene::Refresh()
    {
        const auto room = lobby.Network.GetRoom();
        switch (current)
        {
        case Page::Main:
            SetValue(1, lobby.Error, true);
            break;
        case Page::Host:
        case Page::Direct: {
            const auto field = [&](std::size_t row, std::string text)
            {
                if (!saved.empty() && GetFocus() == row)
                {
                    text.insert(cursor + 1, "]");
                    text.insert(cursor, "[");
                }
                SetValue(row, std::move(text), true, true);
            };
            if (current == Page::Direct)
                field(0, lobby.Address);
            field(current == Page::Host ? 0 : 1, lobby.Port);
            SetValue(current == Page::Host ? 1 : 2, lobby.Error, true);
            break;
        }
        case Page::Browse: {
            const auto live = lobby.Network.GetOffers();
            SetValue(1, live.empty() ? "NO GAMES" : std::to_string(live.size()), true);
            // Keep the address under the cursor fixed until an explicit refresh.
            for (std::size_t i = 0; i < servers.size(); ++i)
            {
                const auto& server = servers[i];
                const auto match = std::ranges::find_if(live, [&](const Offer& offer)
                {
                    return offer.Address == server.Address && offer.Port == server.Port && offer.Name == server.Name;
                });
                if (match == live.end())
                    SetValue(i + 2, "OFFLINE", false);
                else if (match->Different)
                    SetValue(i + 2, std::string(Admission(JoinError::Revision)), false);
                else
                    SetValue(i + 2, match->Full ? "FULL" : server.Address.data(), !match->Full);
            }
            break;
        }
        case Page::Room: {
            const bool hosting = room.Mode == Role::Host;
            const unsigned base = hosting ? 2 : 1;
            if (hosting)
                SetValue(base, std::format("HOSTING {}", room.Port), false);
            else if (room.Local == Unassigned)
                SetValue(base, std::string(Admission(room.Error)), false);
            else
                SetValue(base, "WAITING FOR HOST", false);
            SetValue(base + 1, std::format("{} / {}", std::popcount(room.Members), Capacity), false);
            names.Update(lobby.Network);
            for (std::uint8_t i = 0; i < Capacity; ++i)
            {
                const auto* peer = lobby.Network.GetPlayer(i);
                if (i == room.Local)
                    SetValue(base + 2 + i, "YOU", false);
                else
                    SetValue(base + 2 + i, peer ? names.Get(i) : "-", false);
            }
            break;
        }
        }
    }

    bool LobbyScene::Confirm(black::FrontEnd& frontEnd, std::size_t row)
    {
        switch (current)
        {
        case Page::Main:
            if (row == 1)
                return Connect(Role::Discover, "255.255.255.255");
            return Open(row == 0 ? Page::Host : Page::Direct);
        case Page::Browse:
            if (!row)
            {
                lobby.Network.Stop();
                return Open(Page::Direct);
            }
            return row == 1 ? Open(Page::Browse) : row - 2 < servers.size() && Connect(Role::Guest, servers[row - 2].Address.data());
        case Page::Host:
        case Page::Direct:
            if (auto* field = Field())
            {
                if (saved.empty())
                {
                    saved = *field;
                    cursor = 0;
                    if (field == &lobby.Address)
                    {
                        std::string padded;
                        for (std::size_t first = 0; first < field->size();)
                        {
                            auto part = field->substr(first, field->find('.', first) - first);
                            if (!padded.empty())
                                padded += '.';
                            padded += std::string(3 - part.size(), '0') + part;
                            first += part.size() + 1;
                        }
                        *field = padded;
                    }
                    SetWantsText(true);
                }
                else
                {
                    saved.clear();
                    SetWantsText(false);
                }
                Refresh();
                return true;
            }
            return current == Page::Host ? Connect(Role::Host, "0.0.0.0") : Connect(Role::Guest, lobby.Address);
        case Page::Room:
            if (row == 0 && lobby.Network.GetRoom().Mode == Role::Host)
                return frontEnd.Open(lobby.Mission);
            return GoBack(frontEnd);
        }
        return false;
    }

    bool LobbyScene::GoBack(black::FrontEnd& frontEnd)
    {
        if (current == Page::Main)
            return frontEnd.Open(lobby.Return);
        lobby.Network.Stop();
        return Open(Page::Main);
    }

    bool LobbyScene::HandleInput(black::FrontEnd&, MenuInput input, std::optional<std::size_t>)
    {
        auto* field = Field();
        if (!field || saved.empty() || input == MenuInput::Confirm)
            return false;
        if (input == MenuInput::Back)
        {
            *field = std::exchange(saved, {});
            SetWantsText(false);
        }
        else if (input == MenuInput::Up || input == MenuInput::Down)
        {
            char& digit = (*field)[cursor];
            digit = '0' + (digit - '0' + (input == MenuInput::Up ? 1 : 9)) % 10;
        }
        else if (input == MenuInput::Left || input == MenuInput::Right)
        {
            do
            {
                cursor = (cursor + (input == MenuInput::Left ? field->size() - 1 : 1)) % field->size();
            }
            while ((*field)[cursor] == '.');
        }
        else
            return true;
        Refresh();
        return true;
    }

    void LobbyScene::Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input)
    {
        MenuPageScene::Update(time, input);
        if (saved.empty() && WantsText() && !input.Held(foundry::ui::scene::MenuAction::Confirm))
            SetWantsText(false);
        if (!saved.empty())
        {
            if (auto* field = Field())
                for (auto c : input.GetText())
                {
                    // During text entry the keyboard delivers Enter as text.
                    // Keep it captured until release to avoid reopening the field.
                    if (c == U'\r')
                    {
                        saved.clear();
                        Refresh();
                        break;
                    }
                    if (c >= '0' && c <= '9')
                    {
                        (*field)[cursor] = static_cast<char>(c);
                        do
                        {
                            cursor = (cursor + 1) % field->size();
                        }
                        while ((*field)[cursor] == '.');
                        Refresh();
                    }
                }
        }
        if (current != Page::Browse && current != Page::Room)
            return;
        elapsed += time.Delta;
        if (elapsed < .25f)
            return;
        elapsed = 0;
        if (current == Page::Browse && servers.empty() && !lobby.Network.GetOffers().empty())
            Open(Page::Browse);
        else
            Refresh();
    }
}
