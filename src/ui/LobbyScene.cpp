#include <multiplayer/ui/LobbyScene.hpp>

#include <multiplayer/ui/ChatScene.hpp>
#include <multiplayer/ui/Lobby.hpp>
#include <multiplayer/ui/RadioControl.hpp>
#include <multiplayer/ui/ScreenShare.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/Black.hpp>
#include <foundry/host/Input.hpp>

#include <foundry/input/desktop/DesktopKeys.hpp>
#include <foundry/interface/MenuTiming.hpp>
#include <foundry/ui/options/OptionCatalog.hpp>
#include <foundry/ui/scene/NodeTree.hpp>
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
        constexpr std::size_t RespawnRule = 6;                                                                                                         ///< Player health on the next revival.
        constexpr std::size_t FirstPickup = RespawnRule + 2;                                                                                           ///< Individual pickups follow the master switch.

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

        constexpr unsigned PasteKey = 0x19;       ///< Keyboard V usage, also mapped to the native Back action.
        constexpr float FadeMilliseconds = 180.f; ///< Matches the full-screen INPUT page.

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
        fromPause(destination == LobbyPage::Rules || destination == LobbyPage::Operator || destination == LobbyPage::Players),
        view(GetNodes(), fromPause),
        page(destination)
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
        if (page == LobbyPage::Rules)
            lobby.Settings.Save();
        if (page == LobbyPage::Radio)
            lobby.Radio.GetPage().Close();
        leaving = true;
        clipboard.reset();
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
        if (page == LobbyPage::Rules)
            lobby.Settings.Save();
        if (page == LobbyPage::Radio)
            lobby.Radio.GetPage().Close();
        page = destination;
        selected = first = 0;
        if (page == LobbyPage::Radio)
            lobby.Radio.GetPage().Opened();
        if (page == LobbyPage::Players)
            selected = playerRow;
        if (page == LobbyPage::Watch)
            floating = lobby.Share.IsWatching(targetSlot) && lobby.Share.IsFloating();
        error = notice = {};
        clipboard.reset();
        focusOffer = page == LobbyPage::Browse;
        servers.clear();
        if (page == LobbyPage::Host)
        {
            hosting = {};
            advertised.clear();
        }
        if (page == LobbyPage::Operator)
        {
            room = lobby.Network.GetRoom();
            level = room.Control.Level;
            difficulty = room.Control.Difficulty;
        }
        Poll();
        Refresh();
    }

    bool LobbyScene::GoBack(FrontEnd& frontEnd)
    {
        switch (page)
        {
        case LobbyPage::Unban:
            Open(LobbyPage::Bans);
            return true;
        case LobbyPage::Remove:
            Open(LobbyPage::Player);
            return true;
        case LobbyPage::Watch:
            Open(LobbyPage::Player);
            selected = 2;
            Refresh();
            return true;
        case LobbyPage::Sharing:
        case LobbyPage::Radio:
        case LobbyPage::Player:
        case LobbyPage::Bans:
            Open(LobbyPage::Players);
            return true;
        case LobbyPage::Rules:
        case LobbyPage::Operator:
        case LobbyPage::Players: {
            if (fromPause)
                return frontEnd.Open(page == LobbyPage::Operator ? lobby.Return : foundry::ui::screens::PauseMenuScene::Movie);
            const auto row = page == LobbyPage::Players ? PlayersRow() : RulesRow();
            Open(LobbyPage::Room);
            selected = std::min(row, Count() - 1);
            Refresh();
            return true;
        }
        case LobbyPage::Main:
            return frontEnd.Open(lobby.Return);
        default:
            lobby.Network.Stop();
            Open(LobbyPage::Main);
            return true;
        }
    }

    bool LobbyScene::Confirm(FrontEnd& frontEnd)
    {
        if (page == LobbyPage::Room)
        {
            const auto live = lobby.Network.GetRoom();
            if (live.Control.Operator != room.Control.Operator || live.Local != room.Local || live.Mode != room.Mode)
            {
                Poll();
                Refresh();
                return false;
            }
            if (live.Local >= Capacity || selected == ChatRow() + 1)
                return GoBack(frontEnd);
            if (selected == ChatRow())
                return lobby.Chat.Open(false, true);
        }
        error = notice = {};
        switch (page)
        {
        case LobbyPage::Main:
            if (!selected)
                Open(LobbyPage::Host);
            else if (selected == 1)
                Connect(Role::Discover);
            else if (selected == 2)
                Open(LobbyPage::Direct);
            else if (selected == 3)
                Transfer(false);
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
                    Refresh();
                    return false;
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
            if (!selected)
                Connect(Role::Host);
            else if (selected == 1)
                ChooseAccess(1);
            else
                Edit(selected == 2 ? Field::Port : Field::Address);
            break;
        case LobbyPage::Room:
            if (selected == PlayersRow())
                Open(LobbyPage::Players);
            else if (selected == RulesRow())
                Open(LobbyPage::Rules);
            else if (!selected && room.Mode == Role::Host)
                return frontEnd.Open(lobby.Mission);
            else if (!selected && room.Control.Operator)
                Open(LobbyPage::Operator);
            else
                Transfer(true);
            break;
        case LobbyPage::Players:
        case LobbyPage::Radio:
        case LobbyPage::Watch:
        case LobbyPage::Sharing:
        case LobbyPage::Remove:
        case LobbyPage::Bans:
        case LobbyPage::Unban:
        case LobbyPage::Player:
            Manage(frontEnd);
            break;
        case LobbyPage::Operator:
            OperatorAction(0);
            break;
        case LobbyPage::Rules:
            AdjustRule(1);
            break;
        }
        return error.empty();
    }

    std::size_t LobbyScene::RulesRow() const noexcept
    {
        return room.Mode == Role::Host || room.Control.Operator ? 1 : 0;
    }

    std::size_t LobbyScene::ChatRow() const
    {
        return PlayersRow() + 1;
    }

    std::size_t LobbyScene::Count() const
    {
        switch (page)
        {
        case LobbyPage::Main:
            return 5;
        case LobbyPage::Browse:
            return 2 + servers.size();
        case LobbyPage::Host:
            return hosting.Mode == session::Access::LAN ? 3 : 4;
        case LobbyPage::Direct:
            return 3;
        case LobbyPage::Players:
        case LobbyPage::Radio:
        case LobbyPage::Watch:
        case LobbyPage::Sharing:
        case LobbyPage::Remove:
        case LobbyPage::Bans:
        case LobbyPage::Unban:
        case LobbyPage::Player:
            return ManagementCount();
        case LobbyPage::Room:
            return room.Local < Capacity ? ChatRow() + 2 : 1;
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
        focusOffer = false;
        selected = Adjacent(selected, Count(), direction);
        error = notice = {};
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
            if (focusOffer)
            {
                const auto firstOpen = std::ranges::find_if(live, [](const auto& item)
                {
                    return !item.Full && !item.Different;
                });
                if (firstOpen != live.end())
                {
                    selected = 2 + static_cast<std::size_t>(firstOpen - live.begin());
                    focusOffer = false;
                }
            }
            else if (selected >= 2)
            {
                const auto& prior = servers[selected - 2];
                const auto match = std::ranges::find_if(live, [&](const auto& item)
                {
                    return SameServer(prior, item);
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
        if (page != LobbyPage::Room && page != LobbyPage::Players && page != LobbyPage::Player && page != LobbyPage::Sharing && page != LobbyPage::Watch && page != LobbyPage::Remove)
            return false;
        const auto next = lobby.Network.GetRoom();
        bool changed = room.Mode != next.Mode || room.Members != next.Members || room.Local != next.Local || room.Error != next.Error || room.Port != next.Port || room.Control != next.Control;
        room = next;
        SeatMask live = 0, silent = 0, streams = 0, listening = 0;
        for (std::uint8_t i = 0; i < Capacity; ++i)
        {
            const auto owner = i == room.Local || lobby.Network.GetPlayer(i) ? lobby.Network.GetParticipant(i) : 0;
            changed |= owner != participants[i];
            participants[i] = owner;
            if (!owner)
                continue;
            if (lobby.Share.IsSharing(i))
                live |= 1u << i;
            if (lobby.Share.HasAudio(i))
                streams |= 1u << i;
            if (lobby.Share.IsWatching(i))
                listening |= 1u << i;
            if (lobby.Network.IsMuted(i))
                silent |= 1u << i;
        }
        const auto speakers = lobby.Radio.GetStatus().Speakers;
        changed |= speakers != talking || shared != live || silent != muted || streams != audible || listening != watched;
        audible = streams;
        watched = listening;
        talking = speakers;
        shared = live;
        muted = silent;
        changed |= pending != lobby.Share.Pending() || sharing != lobby.Share.IsSharing() || sourceStatus != lobby.Share.GetStatus();
        if ((pending || sharing) && !lobby.Share.Pending() && !lobby.Share.IsSharing())
            audio = false;
        pending = lobby.Share.Pending();
        sharing = lobby.Share.IsSharing();
        sourceStatus = lobby.Share.GetStatus();
        return changed;
    }

    void LobbyScene::Roster(LobbyPanel& panel)
    {
        panel.Roster = true;
        panel.Status = std::format("{} / {}", std::popcount(static_cast<SeatMask>(room.Members & room.Playable())), PlayerLimit);
        if (room.Local >= Capacity)
        {
            panel.Title = std::format("{}:{}", lobby.Address, lobby.Port);
            panel.Rows[0].Label = room.IsDenied() ? "BACK" : "CANCEL CONNECTION";
            panel.Hint = Admission(room.Error);
            panel.Alert = room.Error != JoinError::None;
            if (panel.Alert && !lobby.Network.GetMismatch().empty())
                panel.Hint += "  " + std::string(lobby.Network.GetMismatch().substr(0, 44));
            return;
        }
        const bool host = room.Mode == Role::Host;
        panel.Title = host ? std::format("HOSTING   /   PORT {}", room.Port) : std::format("{}:{}", lobby.Address, lobby.Port);
        if (host)
            panel.Rows[0].Label = "SELECT MISSION";
        else if (room.Control.Operator)
            panel.Rows[0].Label = "SERVER CONTROL";
        if (const auto& link = lobby.Network.GetInvitation(); host && link)
            panel.Rows[2].Label = link->Token ? "COPY INVITE" : "COPY SERVER LINK";
        panel.Rows[RulesRow()].Label = "SERVER RULES";
        panel.Rows[PlayersRow()].Label = "MANAGE SQUAD";
        panel.Rows[ChatRow()].Label = "SQUAD CHAT";
        panel.Rows[ChatRow() + 1].Label = host ? "CLOSE SERVER" : "LEAVE SERVER";
        if (selected == PlayersRow())
            panel.Hint = "VOICE AND SCREEN SHARING";
        else if (selected == ChatRow())
            panel.Hint = "T   CHAT       /   COMMANDS";
        else if (selected == ChatRow() + 1 && host)
            panel.Hint = "DISCONNECT EVERY PLAYER";
        else if (selected == RulesRow() && !host)
            panel.Hint = "ONLY THE HOST CAN CHANGE THE RULES";
        else if (!host && !room.Control.Operator)
            panel.Hint = "WAITING FOR THE HOST";
        panel.Local = room.Local - room.FirstPlayer();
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
            seat.Value = MediaStatus(i);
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
        const auto partial = value.Exclusive ? "CUSTOM" : "OFF";
        const std::array<LobbyRow, FirstPickup> main = { { { "INFINITE AMMO", Modes[static_cast<unsigned>(value.Infinite)] },
                                                           { "M16A2", Modes[static_cast<unsigned>(value.M16A2)] },
                                                           { "ENEMY DAMAGE", Multiplier(value.EnemyDamage) },
                                                           { "ENEMY HEALTH", Multiplier(value.EnemyHealth) },
                                                           { "ENEMY WAVES", Multiplier(value.EnemyCount) },
                                                           { "FRIENDLY FIRE", value.FriendlyFire ? "ON" : "OFF" },
                                                           { "RESPAWN HEALTH", std::format("{}%", value.RespawnHealth) },
                                                           { "EXCLUSIVE PICKUPS", value.Exclusive == ServerRules::All ? "ON" : partial } } };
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
        constexpr std::array Timing = { "NOW", "NEXT LOAD", "NOW", "NEW SPAWNS", "NEXT WAVE", "NOW", "NEXT REVIVE" };
        panel.Details[0] = { "APPLIES", selected < Timing.size() ? Timing[selected] : "NOW" };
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
            "HEALTH RESTORED BY A TEAMMATE OR CHECKPOINT",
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
            const std::array scales = { &next.EnemyDamage, &next.EnemyHealth, &next.EnemyCount };
            auto& scale = *scales[selected - 2];
            const auto maximum = selected == 4 ? ServerRules::PopulationLimit : ServerRules::Maximum;
            scale = static_cast<std::uint8_t>(1 + Adjacent(scale - 1, maximum, direction));
        }
        else if (selected == 5)
            next.FriendlyFire = !next.FriendlyFire;
        else if (selected == RespawnRule)
        {
            constexpr unsigned Step = 5;
            const unsigned offset = direction > 0 ? next.RespawnHealth : next.RespawnHealth - 1;
            const unsigned percent = direction > 0 ? (offset / Step + 1) * Step : offset / Step * Step;
            if (!percent)
                next.RespawnHealth = ServerRules::FullHealth;
            else
                next.RespawnHealth = static_cast<std::uint8_t>(percent > ServerRules::FullHealth ? Step : percent);
        }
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
            panel.Status = lobby.Region;
        }
        switch (page)
        {
        case LobbyPage::Main: {
            constexpr std::array Hints = { "HOST A CO-OP CAMPAIGN", "FIND SERVERS ON YOUR LOCAL NETWORK", "JOIN USING A LOCAL IP ADDRESS AND PORT", "PASTE A PRIVATE INVITE OR PUBLIC SERVER LINK", "CHANGE YOUR NAME FOR THIS SESSION" };
            panel.Title = "CO-OP CAMPAIGN";
            panel.Rows[0].Label = "CREATE SERVER";
            panel.Rows[1].Label = "JOIN SERVER";
            panel.Rows[2].Label = "DIRECT CONNECT";
            panel.Rows[3].Label = "PASTE INVITE";
            panel.Rows[4] = { "CALLSIGN", lobby.Name, true, true };
            panel.Hint = Hints[selected];
            break;
        }
        case LobbyPage::Host:
            ShowHost(panel);
            break;
        case LobbyPage::Players:
        case LobbyPage::Radio:
        case LobbyPage::Watch:
        case LobbyPage::Sharing:
        case LobbyPage::Remove:
        case LobbyPage::Bans:
        case LobbyPage::Player:
        case LobbyPage::Unban:
            ShowManagement(panel);
            break;
        case LobbyPage::Direct:
            panel.Title = "DIRECT CONNECT";
            panel.Rows[0] = { "SERVER ADDRESS", lobby.Address.empty() ? "IPV4" : lobby.Address, true, true };
            panel.Rows[1] = { "PORT", lobby.Port, true, true };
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
            if (entry->GetField() == Field::Name)
                panel.Hint = "UP TO 18 CHARACTERS";
            else if (entry->GetField() == Field::Port)
                panel.Hint = "PORT RANGE   1 - 65535";
            else if (page == LobbyPage::Host)
                panel.Hint = "IPV4 OR IPV4:PORT   /   CLEAR TO RESET";
            else
                panel.Hint = "IPV4   /   192.168.1.8   OR   192.168.1.8:45410";
        }
        if (!notice.empty())
            panel.Hint = notice;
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
        if (lobby.Share.IsViewing() || viewing || entry || WantsText() || lobby.Chat.Visible() || !frontEnd.GetRequested().empty() || frontEnd.PageState != FrontEnd::RunningPage)
            return;
        // BLACK resolves menu input before the scene receives keyboard events.
        // Let the scene handle Ctrl+V, even when V also maps to the B button.
        const auto* keys = foundry::GetHost().Input;
        if (keys && keys->IsKeyHeld(PasteKey))
        {
            using namespace foundry::input::keys;
            if (pasteHeld || (CanPaste() && (keys->IsKeyHeld(LeftControl) || keys->IsKeyHeld(RightControl))))
                return;
        }
        auto input = frontEnd.Input;
        const auto mouse = TakePointer();
        if (clipboard && input != MenuInput::Back)
            return;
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
                focusOffer = false;
                error = notice = {};
                Refresh();
            }
            if (mouse->Clicked)
            {
                if (target == LobbyTarget::Row)
                {
                    if (const auto percent = view.VolumeAt(mouse->Position); percent >= 0 && IsCurrent())
                    {
                        lobby.Radio.SetPercent(targetSlot, targetID, percent);
                        Refresh();
                        return;
                    }
                    input = MenuInput::Confirm;
                }
                else if (target == LobbyTarget::Back)
                    input = MenuInput::Back;
                else if (target == LobbyTarget::Confirm)
                    input = MenuInput::Confirm;
            }
        }
        if (input == MenuInput::Up || input == MenuInput::Down)
            Step(input == MenuInput::Up ? -1 : 1);
        else if (page == LobbyPage::Host && selected == 1 && (input == MenuInput::Left || input == MenuInput::Right))
            ChooseAccess(input == MenuInput::Left ? -1 : 1);
        else if (page == LobbyPage::Rules && (input == MenuInput::Left || input == MenuInput::Right))
            AdjustRule(input == MenuInput::Left ? -1 : 1);
        else if (page == LobbyPage::Operator && (input == MenuInput::Left || input == MenuInput::Right))
            OperatorAction(input == MenuInput::Left ? -1 : 1);
        else if ((page == LobbyPage::Player || page == LobbyPage::Sharing || page == LobbyPage::Watch || page == LobbyPage::Radio) && (input == MenuInput::Left || input == MenuInput::Right))
            AdjustManager(input == MenuInput::Left ? -1 : 1);
        else if (input == MenuInput::Back)
        {
            if (GoBack(frontEnd) && frontEnd.GetRequested().empty())
                Play(Sound::Back);
        }
        else if (input == MenuInput::Confirm)
        {
            const bool accepted = Confirm(frontEnd);
            if (frontEnd.GetRequested().empty())
                Play(accepted ? Sound::Proceed : Sound::Cancel);
        }
    }

    void LobbyScene::Draw(foundry::ui::scene::Painter& painter, const foundry::ui::scene::FrameTime&)
    {
        if (page == LobbyPage::Room && !leaving && !viewing && !entry && !lobby.Chat.Visible())
            ChatScene::Recent(painter, lobby.Network.GetChat(), true);
    }

    void LobbyScene::Update(const foundry::ui::scene::FrameTime& time, foundry::ui::scene::SceneInput& input)
    {
        if (viewing != lobby.Share.IsViewing())
        {
            viewing = lobby.Share.IsViewing();
            GetNodes().EditTransform(GetNodes().GetRoot()).Visible = !viewing;
            TakePointer();
            if (!viewing)
            {
                if (page == LobbyPage::Watch)
                    floating = lobby.Share.IsFloating();
                Poll();
                Refresh();
            }
        }
        if (viewing && !leaving)
            return;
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
        {
            using namespace foundry::input::keys;
            if (page == LobbyPage::Room && !lobby.Chat.Visible())
            {
                using foundry::input::DesktopKeys;
                const bool command = input.IsKeyPressed(DesktopKeys::Code("Slash"));
                if ((command || input.IsKeyPressed(DesktopKeys::Code(ChatControl::DefaultKey))) && lobby.Chat.Open(command, false))
                    input.ConsumeAll();
            }
            if (!input.IsKeyHeld(PasteKey))
                pasteHeld = false;
            if (CanPaste() && (input.IsKeyHeld(LeftControl) || input.IsKeyHeld(RightControl)) && input.IsKeyPressed(PasteKey))
            {
                pasteHeld = true;
                Transfer(false);
                input.ConsumeAll();
            }
            if (!lobby.Chat.Visible() && !pasteHeld && opacity > 0.f)
                SamplePointer(input);
            else
                TakePointer();
        }
        CompleteTransfer();
        elapsed += time.Delta;
        if (elapsed >= .2f)
        {
            elapsed = 0.f;
            if (Poll())
                Refresh();
        }
        view.Update(time.Delta);
    }

    std::string& LobbyScene::Value(Field field)
    {
        if (field == Field::Name)
            return lobby.Name;
        if (field == Field::Port)
            return lobby.Port;
        return page == LobbyPage::Host ? advertised : lobby.Address;
    }

    void LobbyScene::Edit(Field field)
    {
        error = notice = {};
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
        if (apply && !ApplyDraft())
        {
            Play(Sound::Cancel);
            if (field == Field::Name)
                error = "ENTER A CALLSIGN";
            else if (field == Field::Port)
                error = "USE A PORT BETWEEN 1 AND 65535";
            else
                error = "CHECK THE IPV4 ADDRESS AND PORT";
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
