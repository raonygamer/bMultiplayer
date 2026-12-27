#include <multiplayer/ui/LobbyScene.hpp>

#include <multiplayer/ui/Lobby.hpp>

#include <foundry/black/Black.hpp>

#include <foundry/input/desktop/DesktopKeys.hpp>
#include <foundry/interface/MenuTiming.hpp>
#include <foundry/ui/screens/PauseMenuScene.hpp>

#include <algorithm>
#include <bit>
#include <format>

namespace multiplayer::ui
{
    namespace
    {
        using black::FrontEnd;
        using black::MenuInput;
        using foundry::interface::MenuTiming;
        using foundry::ui::scene::MenuAction;
        using Sound = FrontEnd::Sound; ///< Native front-end navigation cue.

        constexpr std::array<std::uint8_t, 4> Categories = { ServerRules::Weapons, ServerRules::Ammo, ServerRules::Health, ServerRules::Attachments }; ///< Individual pickup rows.
        constexpr std::array<const char*, 3> Modes = { "CAMPAIGN", "OFF", "ON" };                                                                      ///< Reward overrides in wire order.
        constexpr std::size_t FirstPickup = 7;                                                                                                         ///< Individual pickups follow the master switch.

        constexpr std::size_t RegroupRule = FirstPickup + Categories.size();                                                                                     ///< Last row controls both ways to regroup.
        constexpr std::array<std::uint16_t, 14> Delays = { 0, 250, 500, 750, 1000, 1500, 2000, 3000, 5000, 10000, 15000, 30000, 60000, ServerRules::NoRegroup }; ///< Ordered server menu choices.

        /// @param delay Milliseconds or the disabled sentinel.
        /// @return Caption for the current rule, including custom dedicated values.
        std::string RegroupLabel(std::uint16_t delay)
        {
            if (delay == ServerRules::NoRegroup)
                return "OFF";
            if (!delay)
                return "INSTANT";
            return std::format("{} MS", delay);
        }

        /// @param quarters Native strength in increments of one quarter.
        /// @return Room multiplier in the menu's numeric alphabet.
        std::string Multiplier(std::uint8_t quarters)
        {
            return std::format("{:.2f}X", ServerRules::Scale(quarters));
        }

        constexpr float FadeMilliseconds = 180.f; ///< Match the native fullscreen pages.

        /// @param a First snapshot of a host.
        /// @param b Another LAN response.
        /// @return Whether the same room is still being advertised.
        bool SameServer(const Offer& a, const Offer& b)
        {
            return a.Address == b.Address && a.Port == b.Port && a.Name == b.Name;
        }

        /// @param value Current position.
        /// @param count Size of the row or column.
        /// @param step Scroll direction.
        /// @return Adjacent position with wrapping.
        std::size_t Adjacent(std::size_t value, std::size_t count, int step)
        {
            return (value + (step > 0 ? 1 : count - 1)) % count;
        }
    }

    LobbyScene::LobbyScene(Lobby& state, LobbyPage destination) :
        lobby(state),
        view(GetNodes()),
        page(destination),
        fromPause(destination == LobbyPage::Rules || destination == LobbyPage::Operator)
    {
        Open(destination);
    }

    void LobbyScene::Prepare(FrontEnd& frontEnd)
    {
        frontEnd.AllowAttractMode = 0;
        opacity = MenuTiming::HasAnimations() ? 0.f : 1.f;
        GetNodes().EditTransform(GetNodes().GetRoot()).Opacity = opacity;
        Play(Sound::Expand);
    }

    bool LobbyScene::Release()
    {
        leaving = true;
        SetWantsText(false);
        entry.reset();
        if (page == LobbyPage::Browse && lobby.Network.GetRoom().Mode == Role::Discover)
            lobby.Network.Stop();
        Play(Sound::Collapse);
        return MenuTiming::HasAnimations() && opacity > 0.f;
    }

    bool LobbyScene::IsPlayedOut() const
    {
        return leaving && opacity <= 0.f;
    }

    void LobbyScene::Open(LobbyPage destination)
    {
        page = destination;
        selected = first = 0;
        error = {};
        servers.clear();
        if (page == LobbyPage::Operator)
        {
            room = lobby.Network.GetRoom();
            level = room.Control.Level;
            difficulty = room.Control.Difficulty;
        }
        Poll();
        Refresh();
    }

    void LobbyScene::GoBack(FrontEnd& frontEnd)
    {
        if (page == LobbyPage::Rules || page == LobbyPage::Operator)
        {
            if (fromPause)
                frontEnd.Open(page == LobbyPage::Operator ? lobby.Return : foundry::ui::screens::PauseMenuScene::Movie);
            else
            {
                Open(LobbyPage::Room);
                selected = std::min<std::size_t>(1, Count() - 1);
                Refresh();
                Play(Sound::Back);
            }
            return;
        }
        if (page == LobbyPage::Main)
        {
            frontEnd.Open(lobby.Return);
            return;
        }
        lobby.Network.Stop();
        Open(LobbyPage::Main);
        Play(Sound::Back);
    }

    void LobbyScene::Connect(Role mode)
    {
        const auto port = EndpointEntry::Port(lobby.Port);
        if (mode == Role::Guest && lobby.Address.empty())
        {
            error = "ENTER A SERVER ADDRESS";
            selected = 0;
        }
        else
        {
            if (lobby.Network.GetRoom().Mode == Role::Discover)
                lobby.Network.Stop();
            const std::string_view address = mode == Role::Host ? "0.0.0.0" : mode == Role::Discover ? "255.255.255.255"
                                                                                                     : std::string_view(lobby.Address);
            if (port && lobby.Network.Start(mode, address, *port, lobby.Name))
            {
                Open(mode == Role::Discover ? LobbyPage::Browse : LobbyPage::Room);
                return;
            }
            if (page == LobbyPage::Browse)
                Open(LobbyPage::Direct);
            error = mode == Role::Host ? "CANNOT OPEN THIS PORT" : mode == Role::Discover ? "LAN SEARCH UNAVAILABLE"
                                                                                          : "CANNOT CONNECT";
        }
        Play(Sound::Cancel);
        Refresh();
    }

    void LobbyScene::Confirm(FrontEnd& frontEnd)
    {
        if (page == LobbyPage::Room && selected != 1 && (selected || (room.Mode != Role::Host && !room.Control.Operator)))
            return GoBack(frontEnd);
        Play(Sound::Proceed);
        switch (page)
        {
        case LobbyPage::Main:
            if (!selected)
                Open(LobbyPage::Host);
            else if (selected == 1)
                Connect(Role::Discover);
            else if (selected == 2)
                Open(LobbyPage::Direct);
            else
                Edit(Field::Name);
            break;
        case LobbyPage::Browse:
            if (!selected)
            {
                lobby.Network.Stop();
                Open(LobbyPage::Direct);
            }
            else if (selected == 1)
                Connect(Role::Discover);
            else
            {
                const auto& target = servers[selected - 2];
                const auto live = lobby.Network.GetOffers();
                const auto match = std::ranges::find_if(live, [&](const auto& item)
                {
                    return SameServer(target, item);
                });
                if (match == live.end() || match->Full || match->Different)
                {
                    error = match == live.end() ? "SERVER OFFLINE" : Admission(match->Different ? JoinError::Revision : JoinError::Full);
                    Play(Sound::Cancel);
                    Refresh();
                    return;
                }
                lobby.Address = target.Address.data();
                lobby.Port = std::to_string(target.Port);
                Connect(Role::Guest);
            }
            break;
        case LobbyPage::Direct:
            if (selected == 2)
                Connect(Role::Guest);
            else
                Edit(selected ? Field::Port : Field::Address);
            break;
        case LobbyPage::Host:
            if (selected)
                Connect(Role::Host);
            else
                Edit(Field::Port);
            break;
        case LobbyPage::Room:
            if (!selected && lobby.Network.GetRoom().Mode == Role::Host)
                frontEnd.Open(lobby.Mission);
            else if (!selected && lobby.Network.GetRoom().Control.Operator)
                Open(LobbyPage::Operator);
            else
                Open(LobbyPage::Rules);
            break;
        case LobbyPage::Operator:
            OperatorAction(0);
            break;
        case LobbyPage::Rules:
            AdjustRule(1);
            break;
        }
    }

    std::size_t LobbyScene::Count() const
    {
        switch (page)
        {
        case LobbyPage::Main:
            return 4;
        case LobbyPage::Browse:
            return 2 + servers.size();
        case LobbyPage::Host:
            return 2;
        case LobbyPage::Direct:
            return 3;
        case LobbyPage::Room:
            if (room.Mode == Role::Host || room.Control.Operator)
                return 3;
            return room.Local < Capacity ? 2 : 1;
        case LobbyPage::Operator:
            return room.Control.Operator ? 3 : 1;
        case LobbyPage::Rules:
            return RegroupRule + 1;
        }
        return 0;
    }

    void LobbyScene::Step(int direction)
    {
        if (Count() <= 1)
            return;
        selected = Adjacent(selected, Count(), direction);
        error = {};
        Play(Sound::Scroll);
        Refresh();
    }

    bool LobbyScene::Poll()
    {
        if (page == LobbyPage::Browse)
        {
            const auto live = lobby.Network.GetOffers();
            if (std::ranges::equal(servers, live, [](const Offer& a, const Offer& b)
            {
                return SameServer(a, b) && a.Full == b.Full && a.Different == b.Different;
            }))
                return false;
            if (selected >= 2)
            {
                const auto& focus = servers[selected - 2];
                const auto match = std::ranges::find_if(live, [&](const auto& item)
                {
                    return SameServer(focus, item);
                });
                selected = match == live.end() ? 1 : 2 + static_cast<std::size_t>(match - live.begin());
            }
            servers.assign(live.begin(), live.end());
            error = {};
            return true;
        }
        if (page == LobbyPage::Rules)
        {
            const auto before = rules;
            rules = lobby.Settings.Get();
            return rules != before;
        }
        if (page == LobbyPage::Operator)
        {
            const auto next = lobby.Network.GetRoom();
            if (next.Control == room.Control)
                return false;
            room = next;
            error = {};
            selected = 0;
            level = room.Control.Level;
            difficulty = room.Control.Difficulty;
            return true;
        }
        if (page != LobbyPage::Room)
            return false;
        const auto next = lobby.Network.GetRoom();
        bool changed = room.Mode != next.Mode || room.Members != next.Members || room.Local != next.Local || room.Error != next.Error || room.Port != next.Port || room.Control != next.Control;
        room = next;
        for (std::uint8_t i = 0; i < Capacity; ++i)
        {
            const auto owner = lobby.Network.GetPlayer(i) ? lobby.Network.GetParticipant(i) : 0;
            changed |= owner != participants[i];
            participants[i] = owner;
        }
        return changed;
    }

    void LobbyScene::Roster(LobbyPanel& panel)
    {
        const bool hosting = room.Mode == Role::Host;
        panel.Roster = true;
        panel.Title = hosting ? std::format("HOSTING   /   UDP {}", room.Port) : std::format("{}:{}", lobby.Address, lobby.Port);
        panel.Status = std::format("SQUAD   /   {} OF {}", std::popcount(room.Members), PlayerLimit);
        panel.Local = room.Local == Unassigned ? Unassigned : room.Local - room.FirstPlayer();
        if (hosting)
        {
            panel.Rows[0].Label = "SELECT MISSION";
            panel.Rows[1].Label = "SERVER RULES";
            panel.Rows[2].Label = "CLOSE SERVER";
            panel.Hint = "GUESTS WILL FOLLOW YOU INTO THE MISSION";
        }
        else
        {
            if (room.IsDenied())
                panel.Rows[0].Label = "BACK";
            else
                panel.Rows[0].Label = room.Local == Unassigned ? "CANCEL CONNECTION" : "LEAVE SERVER";
            panel.Hint = room.Local == Unassigned ? Admission(room.Error) : "WAITING FOR THE HOST TO SELECT A MISSION";
            panel.Alert = room.Error != JoinError::None;
            if (panel.Alert && !lobby.Network.GetMismatch().empty())
                panel.Hint = std::string(Admission(room.Error)) + "  " + std::string(lobby.Network.GetMismatch().substr(0, 44));
            if (room.Local < Capacity)
                panel.Rows[1].Label = "SERVER RULES";
            if (room.Control.Operator)
            {
                panel.Rows[0].Label = "SERVER CONTROL";
                panel.Rows[2].Label = "LEAVE SERVER";
                panel.Hint = "SELECT A MISSION OR WAIT FOR THE SERVER";
            }
        }
        names.Update(lobby.Network);
        for (std::uint8_t i = room.FirstPlayer(); i < room.RouteLimit(); ++i)
        {
            auto& seat = panel.Details[i - room.FirstPlayer()];
            seat.Enabled = (room.Members & (1u << i)) != 0;
            seat.Label = seat.Enabled ? names.Get(i) : "OPEN";
            if (i == room.Local && seat.Label.empty())
                seat.Label = lobby.Name;
            if (seat.Label.empty())
                seat.Label = "CONNECTING";
            if (!seat.Enabled)
                continue;
            if (i == room.Local)
                seat.Value = i ? "YOU" : "HOST   /   YOU";
            else if (!i)
                seat.Value = "HOST";
        }
    }

    void LobbyScene::ShowRules(LobbyPanel& panel) const
    {
        constexpr std::array<const char*, 4> Names = { "WEAPONS", "AMMUNITION", "HEALTH KITS", "SUPPRESSORS" };
        const auto value = rules.value_or(ServerRules{});
        const bool host = lobby.Network.GetRoom().Mode == Role::Host;
        panel.Title = "SERVER RULES";
        panel.Status = host ? "HOST" : "VIEW ONLY";
        panel.CompactValues = true;
        const std::array<LobbyRow, FirstPickup> main = { { { "INFINITE AMMO", Modes[static_cast<unsigned>(value.Infinite)] },
                                                           { "M16A2", Modes[static_cast<unsigned>(value.M16A2)] },
                                                           { "ENEMY DAMAGE", Multiplier(value.EnemyDamage) },
                                                           { "ENEMY HEALTH", Multiplier(value.EnemyHealth) },
                                                           { "ENEMY WAVES", Multiplier(value.EnemyCount) },
                                                           { "FRIENDLY FIRE", value.FriendlyFire ? "ON" : "OFF" },
                                                           { "EXCLUSIVE PICKUPS", value.Exclusive == ServerRules::All ? "ON" : value.Exclusive ? "CUSTOM"
                                                                                                                                               : "OFF" } } };
        for (std::size_t i = 0; i < panel.Count; ++i)
        {
            const auto index = panel.First + i;
            auto& row = panel.Rows[i];
            if (index < main.size())
                row = main[index];
            else if (index == RegroupRule)
                row = { "REGROUP", RegroupLabel(value.RegroupDelay) };
            else
            {
                const auto item = index - main.size();
                row = { Names[item], value.Exclusive & Categories[item] ? "EXCLUSIVE" : "SHARED" };
            }
            row.Enabled = host && rules.has_value();
            if (!rules)
                row.Value = "...";
        }
        panel.Details = {};
        panel.Details[0] = { "APPLIES", selected == 1 ? "NEXT LOAD" : selected == 3 ? "NEW SPAWNS"
                                                                  : selected == 4   ? "NEXT WAVE"
                                                                                    : "NOW" };
        panel.Details[1] = { "CHANGES", "HOST ONLY" };
        if (rules)
        {
            panel.Details[3] = { "DAMAGE", main[2].Value };
            panel.Details[4] = { "HEALTH", main[3].Value };
            panel.Details[5] = { "WAVES", main[4].Value };
        }
        constexpr std::array<const char*, FirstPickup> Hints = {
            "CAMPAIGN USES THE HOST'S AMMO SETTINGS",
            "START WITH THE M16A2 ON THE NEXT MISSION LOAD",
            "DAMAGE DEALT BY ENEMIES TO PLAYERS",
            "STARTING HEALTH OF NEW ENEMIES",
            "CLEAR EACH WAVE BEFORE THE NEXT ONE ARRIVES",
            "ALLOW DAMAGE BETWEEN PLAYERS",
            "EXCLUSIVE ITEMS GO TO THE FIRST PLAYER TO PICK THEM UP"
        };
        if (rules && selected == RegroupRule)
            panel.Hint = "DELAY FOR BOTH THE SHORTCUT AND THE PAUSE MENU";
        else
            panel.Hint = rules ? Hints[std::min(selected, Hints.size() - 1)] : "WAITING FOR SERVER RULES";
    }

    void LobbyScene::AdjustRule(int direction)
    {
        if (!rules || lobby.Network.GetRoom().Mode != Role::Host)
            return;
        auto next = *rules;
        if (selected < 2)
        {
            auto& mode = selected ? next.M16A2 : next.Infinite;
            mode = static_cast<RuleMode>(Adjacent(static_cast<std::size_t>(mode), Modes.size(), direction));
        }
        else if (selected < 5)
        {
            auto& scale = selected == 2 ? next.EnemyDamage : selected == 3 ? next.EnemyHealth
                                                                           : next.EnemyCount;
            const auto maximum = selected == 4 ? ServerRules::PopulationLimit : ServerRules::Maximum;
            scale = static_cast<std::uint8_t>(1 + Adjacent(scale - 1, maximum, direction));
        }
        else if (selected == 5)
            next.FriendlyFire = !next.FriendlyFire;
        else if (selected == FirstPickup - 1)
            next.Exclusive = next.Exclusive == ServerRules::All ? 0 : ServerRules::All;
        else if (selected == RegroupRule)
        {
            const auto nextDelay = std::ranges::lower_bound(Delays, next.RegroupDelay);
            const auto index = static_cast<std::size_t>(nextDelay - Delays.begin());
            if (direction > 0 && *nextDelay != next.RegroupDelay)
                next.RegroupDelay = *nextDelay;
            else
                next.RegroupDelay = Delays[Adjacent(index, Delays.size(), direction)];
        }
        else
            next.Exclusive ^= Categories[selected - FirstPickup];
        if (lobby.Settings.Set(lobby.Network, next))
        {
            rules = next;
            error = {};
        }
        else
            error = "SERVER RULES UNAVAILABLE";
        Refresh();
    }

    void LobbyScene::Refresh()
    {
        LobbyPanel panel;
        panel.Region = "BLACK   /   " + lobby.Region;
        const auto count = Count();
        selected = std::min(selected, count - 1);
        panel.Count = std::min(count, LobbyPanel::Lines);
        first = std::min({ first, selected, count - panel.Count });
        if (selected >= first + panel.Count)
            first = selected + 1 - panel.Count;
        panel.First = first;
        panel.Selected = selected;
        if (page != LobbyPage::Room)
        {
            panel.Status = "SESSION";
            panel.Details[0] = page == LobbyPage::Main ? LobbyRow{ "NETWORK", "LAN / DIRECT" } : LobbyRow{ "CALLSIGN", lobby.Name };
            panel.Details[1] = { "MODE", "CAMPAIGN" };
            panel.Details[2] = { "PLAYERS", std::format("1 - {}", PlayerLimit) };
            if (page == LobbyPage::Browse || page == LobbyPage::Main)
                panel.Details[3] = { "PORT", "UDP " + lobby.Port };
        }
        switch (page)
        {
        case LobbyPage::Main: {
            constexpr std::array Hints = { "HOST A CO-OP CAMPAIGN", "FIND SERVERS ON YOUR LOCAL NETWORK", "JOIN USING AN IP ADDRESS AND PORT", "CHANGE YOUR NAME FOR THIS SESSION" };
            panel.Title = "CO-OP CAMPAIGN";
            panel.Rows[0].Label = "CREATE SERVER";
            panel.Rows[1].Label = "JOIN SERVER";
            panel.Rows[2].Label = "DIRECT CONNECT";
            panel.Rows[3] = { "CALLSIGN", lobby.Name, true, true };
            panel.Hint = Hints[selected];
            break;
        }
        case LobbyPage::Host:
            panel.Title = "CREATE SERVER";
            panel.Rows[0] = { "UDP PORT", lobby.Port, true, true };
            panel.Rows[1].Label = "CREATE SERVER";
            panel.Hint = "PLAYERS ON YOUR NETWORK CAN JOIN FROM THE SERVER LIST";
            break;
        case LobbyPage::Direct:
            panel.Title = "DIRECT CONNECT";
            panel.Rows[0] = { "SERVER ADDRESS", lobby.Address.empty() ? "IPV4" : lobby.Address, true, true };
            panel.Rows[1] = { "UDP PORT", lobby.Port, true, true };
            panel.Rows[2].Label = "CONNECT";
            panel.Hint = "USE AN IPV4 ADDRESS OR PASTE THE ADDRESS AND PORT TOGETHER";
            break;
        case LobbyPage::Browse:
            panel.Title = std::format("LAN SERVERS   /   {}", servers.size());
            panel.Hint = servers.empty() ? "SEARCHING THE LOCAL NETWORK" : "SELECT A SERVER OR ENTER ITS ADDRESS";
            for (std::size_t i = 0; i < panel.Count; ++i)
            {
                auto& row = panel.Rows[i];
                const auto index = first + i;
                if (index < 2)
                {
                    row.Label = index ? "REFRESH" : "DIRECT CONNECT";
                    continue;
                }
                const auto& server = servers[index - 2];
                row.Label = Caption(server.Name.data());
                row.Enabled = !server.Full && !server.Different;
                row.Value = row.Enabled ? std::format("{}:{}", server.Address.data(), server.Port) : server.Different ? "WRONG REGION"
                                                                                                                      : "FULL";
                if (index == selected)
                {
                    panel.Status = "SERVER";
                    panel.Details[0] = { "HOST", row.Label };
                    panel.Details[1] = { "ADDRESS", server.Address.data() };
                    panel.Details[2] = { "PORT", std::to_string(server.Port) };
                    panel.Details[3] = { "STATUS", row.Enabled ? "OPEN" : row.Value };
                    if (!row.Enabled)
                        panel.Hint = Admission(server.Different ? JoinError::Revision : JoinError::Full);
                }
            }
            break;
        case LobbyPage::Rules:
            ShowRules(panel);
            break;
        case LobbyPage::Operator:
            ShowOperator(panel);
            break;
        case LobbyPage::Room:
            Roster(panel);
            break;
        }
        if (entry)
        {
            panel.Status = "KEYPAD";
            panel.Hint = entry->GetField() == Field::Name ? "UP TO 18 CHARACTERS" : entry->GetField() == Field::Port ? "PORT RANGE   1 - 65535"
                                                                                                                     : "IPV4   /   192.168.1.8   OR   192.168.1.8:45410";
        }
        if (!error.empty())
        {
            panel.Alert = true;
            panel.Hint = error;
        }
        view.Show(panel, entry, key);
    }

    void LobbyScene::FrontEndUpdate(FrontEnd& frontEnd)
    {
        if (leaving)
            return;
        // The original movie is still a title menu. It normally enables the
        // attract film again as soon as the operator profile changes.
        frontEnd.AllowAttractMode = 0;
        if (entry || WantsText() || !frontEnd.GetRequested().empty() || frontEnd.PageState != FrontEnd::RunningPage)
            return;
        auto input = frontEnd.Input;
        const auto mouse = TakePointer();
        if (mouse && input == MenuInput::None)
        {
            std::size_t index = 0;
            const auto target = view.TargetAt(mouse->Position, index);
            if (mouse->Wheel)
            {
                Step(mouse->Wheel > 0 ? -1 : 1);
                return;
            }
            if (target == LobbyTarget::Row && selected != index)
            {
                selected = index;
                error = {};
                Refresh();
            }
            if (mouse->Clicked)
            {
                if (target == LobbyTarget::Back)
                    input = MenuInput::Back;
                else if (target == LobbyTarget::Confirm || target == LobbyTarget::Row)
                    input = MenuInput::Confirm;
            }
        }
        if (input == MenuInput::Back)
            GoBack(frontEnd);
        else if (input == MenuInput::Up || input == MenuInput::Down)
            Step(input == MenuInput::Up ? -1 : 1);
        else if (page == LobbyPage::Rules && (input == MenuInput::Left || input == MenuInput::Right))
            AdjustRule(input == MenuInput::Left ? -1 : 1);
        else if (page == LobbyPage::Operator && (input == MenuInput::Left || input == MenuInput::Right))
            OperatorAction(input == MenuInput::Left ? -1 : 1);
        else if (input == MenuInput::Confirm)
            Confirm(frontEnd);
    }

    void LobbyScene::Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input)
    {
        const float step = MenuTiming::HasAnimations() ? MovieMilliseconds(time.Delta) / FadeMilliseconds : 1.f;
        const float next = std::clamp(opacity + (leaving ? -step : step), 0.f, 1.f);
        if (opacity != next)
            GetNodes().EditTransform(GetNodes().GetRoot()).Opacity = opacity = next;
        if (leaving)
            return;
        if (entry)
        {
            Type(input);
            input.ConsumeAll();
        }
        else if (WantsText())
        {
            // Keep Enter captured until release. Otherwise a held button can
            // reopen the same field, or Back can dismiss the whole page.
            if (!input.Held(MenuAction::Confirm) && !input.Held(MenuAction::Back))
                SetWantsText(false);
            input.ConsumeAll();
        }
        else
            SamplePointer(input);
        elapsed += time.Delta;
        if (elapsed >= .2f)
        {
            elapsed = 0.f;
            if (Poll())
                Refresh();
        }
        view.Update(time.Delta);
    }

    std::string& LobbyScene::Value(Field field) const
    {
        return field == Field::Name ? lobby.Name : field == Field::Port ? lobby.Port
                                                                        : lobby.Address;
    }

    void LobbyScene::Edit(Field field)
    {
        error = {};
        key = 0;
        dragging = false;
        entry.emplace(field, Value(field));
        SetWantsText(true);
        Refresh();
    }

    void LobbyScene::Finish(bool apply)
    {
        const auto field = entry->GetField();
        error = {};
        if (apply && !entry->Apply(Value(field), lobby.Port))
        {
            Play(Sound::Cancel);
            error = field == Field::Name ? "ENTER A CALLSIGN" : field == Field::Port ? "USE A PORT BETWEEN 1 AND 65535"
                                                                                     : "CHECK THE IPV4 ADDRESS AND PORT";
        }
        else
        {
            Play(apply ? Sound::Proceed : Sound::Back);
            entry.reset();
        }
        Refresh();
    }

    void LobbyScene::Command(char command)
    {
        error = {};
        switch (command)
        {
        case '\r':
            Finish(true);
            return;
        case '\b':
            entry->Erase(false);
            break;
        case '\f':
            entry->SelectAll();
            entry->Erase(false);
            break;
        case '<':
        case '>':
            entry->Move(command == '>');
            break;
        default: {
            const char32_t character = command;
            if (!entry->Insert(std::u32string_view(&character, 1)))
                error = "FIELD FULL";
            break;
        }
        }
        Refresh();
    }

    void LobbyScene::Type(foundry::ui::scene::SceneInput& input)
    {
        using namespace foundry::input::keys;
        constexpr unsigned Home = 0x4A; ///< Keyboard Home usage.
        constexpr unsigned End = 0x4D;  ///< Keyboard End usage.
        if (input.Pressed(MenuAction::Back))
        {
            Finish(false);
            return;
        }
        const bool shift = input.IsKeyHeld(LeftShift) || input.IsKeyHeld(RightShift);
        const bool control = input.IsKeyHeld(LeftControl) || input.IsKeyHeld(RightControl);
        const auto pad = EntryPad::For(entry->GetField());
        if (!input.IsPointerHeld())
            dragging = false;
        if (const auto point = input.GetPointer(); point && input.GetText().empty() && (input.IsClicked() || input.IsPointerMoved()))
        {
            std::size_t index = 0;
            const auto target = view.TargetAt(*point, index);
            if (dragging || (input.IsClicked() && target == LobbyTarget::Row && index == selected))
            {
                entry->Place(view.GetPosition(*point), dragging || shift);
                dragging = true;
                Refresh();
                return;
            }
            if (target == LobbyTarget::Key)
            {
                if (input.IsClicked())
                {
                    key = index;
                    Command(pad.Keys[key]);
                    return;
                }
                if (key != index)
                {
                    key = index;
                    Refresh();
                }
            }
            if (input.IsClicked() && (target == LobbyTarget::Back || target == LobbyTarget::Confirm))
            {
                Finish(target == LobbyTarget::Confirm);
                return;
            }
        }
        auto text = input.GetText();
        if (!text.empty())
        {
            error = {};
            while (!text.empty())
            {
                if (text.front() == U'\r' || text.front() == U'\n')
                {
                    Finish(true);
                    return;
                }
                if (text.front() == U'\b')
                {
                    entry->Erase(false);
                    text.remove_prefix(1);
                    continue;
                }
                const auto length = std::min(text.size(), text.find_first_of(U"\b\r\n"));
                if (!entry->Insert(text.substr(0, length)))
                {
                    error = "INVALID CHARACTER OR FIELD TOO LONG";
                    break;
                }
                text.remove_prefix(length);
            }
            Refresh();
            return;
        }

        const int dx = input.Pressed(MenuAction::Right) - input.Pressed(MenuAction::Left);
        const int dy = input.Pressed(MenuAction::Down) - input.Pressed(MenuAction::Up);
        if (control && input.IsKeyPressed(A))
            entry->SelectAll();
        else if (input.IsKeyPressed(Home) || input.IsKeyPressed(End))
            entry->Place(input.IsKeyPressed(Home) ? 0 : entry->Text().size(), shift);
        else if (input.IsKeyPressed(Delete))
            entry->Erase(true);
        else if (dx && (input.IsKeyHeld(Left) || input.IsKeyHeld(Right)))
            entry->Move(dx > 0, shift);
        else if (input.Pressed(MenuAction::Start))
        {
            Finish(true);
            return;
        }
        else if (!input.IsKeyboard() && input.Pressed(MenuAction::Confirm))
        {
            Command(pad.Keys[key]);
            return;
        }
        else if (dx || dy)
        {
            const auto column = key % pad.Columns;
            const auto row = key / pad.Columns;
            key = dx ? row * pad.Columns + Adjacent(column, pad.Columns, dx) : Adjacent(row, pad.Keys.size() / pad.Columns, dy) * pad.Columns + column;
            Play(Sound::Scroll);
        }
        else
            return;
        error = {};
        Refresh();
    }
}
