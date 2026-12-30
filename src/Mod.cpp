#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Ammunition.hpp>
#include <multiplayer/campaign/Combat.hpp>
#include <multiplayer/campaign/Dedicated.hpp>
#include <multiplayer/campaign/Pause.hpp>
#include <multiplayer/campaign/Player.hpp>
#include <multiplayer/campaign/Progression.hpp>
#include <multiplayer/campaign/RoomSettings.hpp>
#include <multiplayer/campaign/Simulation.hpp>
#include <multiplayer/campaign/WorldEvents.hpp>
#include <multiplayer/session/Session.hpp>
#include <multiplayer/session/Validation.hpp>
#include <multiplayer/ui/Backpack.hpp>
#include <multiplayer/ui/Callsigns.hpp>
#include <multiplayer/ui/HUD.hpp>
#include <multiplayer/ui/Lobby.hpp>
#include <multiplayer/ui/MissionResults.hpp>
#include <multiplayer/ui/RadioControl.hpp>
#include <multiplayer/ui/ScreenShare.hpp>

#include <foundry/Features.hpp>
#include <foundry/I18n.hpp>
#include <foundry/Mod.hpp>
#include <foundry/Runtime.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/events/EventBus.hpp>
#include <foundry/ui/FrontEndPageRegistry.hpp>
#include <foundry/ui/debug/DebugMenuAccess.hpp>

#include <nlohmann/json.hpp>

#if defined(MULTIPLAYER_SCENARIOS)
#include "Scenario.hpp"
#endif

#include <chrono>
#include <cmath>
#include <fstream>
#include <memory>
#include <optional>
#include <stdexcept>

namespace multiplayer
{
    namespace
    {
        /// Identities verified against both retail default.xbe files.
        constexpr std::string_view USA = "c5bfed25449c8212d7a976f15246e87ead57713f";
        constexpr std::string_view Europe = "796ad8369354e48aa15644d4707dd70bd3bc3b4c"; ///< European default.xbe.

        /// Networking and campaign state owned by one non-reloadable mod instance.
        class Campaign
        {
        public:
            /// @param image Executable identity for session admission.
            /// @param context Mod identity and asset root.
            Campaign(std::string_view image, foundry::ModContext& context) :
                texts(foundry::GetRuntime().GetTexts().Attach(context.ID, context.Directory)),
                validation(image),
                configuration(context.DataDirectory / "session.json"),
                Settings(context.DataDirectory / "server_rules.json"),
                Network(foundry::GetRuntime().GetNetworkContexts(), context.Self, context.DataDirectory / "bans.txt"),
                radio(context),
                debugMenu(foundry::GetRuntime().GetEvents().Subscribe<foundry::ui::debug::DebugMenuAccess>([this](auto& access)
            {
                if (Network.GetRoom().Mode == Role::Guest)
                    access.Deny();
            }))
            {
                lobby.Region = image == USA ? "USA" : "EUROPE";
                if (!texts || !texts->Asset("assets/translations/menu.json"))
                    foundry::Logger::Warn("multiplayer: menu translations unavailable");
            }

            /// Drop the native scene before releasing its borrowed campaign services.
            ~Campaign()
            {
                auto& scenes = foundry::GetRuntime().GetScenes();
                if (hud && scenes.Contains(hud))
                    scenes.Remove(*hud);
            }

            /// @param file Optional local session configuration.
            void Configure(const std::filesystem::path& file)
            {
                std::ifstream input(file);
                if (!input)
                    return;
                try
                {
                    const auto options = nlohmann::json::parse(input);
                    const auto mode = options.value("role", "offline");
                    if (mode == "offline")
                        return;
                    auto rules = Settings.GetDefaults();
                    const bool server = mode == "dedicated";
                    if (server || mode == "host")
                    {
                        const auto toggle = [&](const char* key, RuleMode fallback)
                        {
                            if (!options.contains(key))
                                return fallback;
                            return options.at(key).get<bool>() ? RuleMode::On : RuleMode::Off;
                        };
                        const auto multiplier = [&](const char* key, unsigned upper, std::uint8_t fallback)
                        {
                            const auto value = options.value(key, static_cast<double>(ServerRules::Scale(fallback))) * ServerRules::Unit;
                            if (!(value >= 1 && value <= upper && std::floor(value) == value))
                                throw std::invalid_argument(key);
                            return static_cast<std::uint8_t>(value);
                        };
                        const bool enabled = rules.RegroupDelay != ServerRules::NoRegroup;
                        const auto delay = options.value("regroup_delay_ms", nlohmann::json(enabled ? rules.RegroupDelay : ServerRules::DefaultRegroup));
                        if (!delay.is_number_unsigned() || delay > ServerRules::MaximumRegroup)
                            throw std::invalid_argument("regroup_delay_ms");
                        rules.RegroupDelay = options.value("regroup", enabled || options.contains("regroup_delay_ms")) ? delay.get<std::uint16_t>() : ServerRules::NoRegroup;
                        const auto percent = options.value("respawn_health_percent", nlohmann::json(rules.RespawnHealth));
                        if (!percent.is_number_unsigned() || percent == 0 || percent > ServerRules::FullHealth)
                            throw std::invalid_argument("respawn_health_percent");
                        rules.RespawnHealth = percent.get<std::uint8_t>();
                        rules.FriendlyFire = options.value("friendly_fire", rules.FriendlyFire);
                        rules.EnemyDamage = multiplier("enemy_damage", ServerRules::Maximum, rules.EnemyDamage);
                        rules.EnemyHealth = multiplier("enemy_health", ServerRules::Maximum, rules.EnemyHealth);
                        rules.EnemyCount = multiplier("enemy_count", ServerRules::PopulationLimit, rules.EnemyCount);
                        rules.Infinite = toggle("infinite_ammo", rules.Infinite);
                        rules.M16A2 = toggle("m16a2", rules.M16A2);
                        if (options.contains("exclusive_pickups"))
                            rules.Exclusive = options.at("exclusive_pickups").get<bool>() ? ServerRules::All : 0;
                    }
                    auto address = options.value("address", "127.0.0.1");
                    const auto port = options.value("port", nlohmann::json(DefaultPort));
                    if ((!server && mode != "host" && mode != "guest") || !port.is_number_unsigned() || port == 0 || port > 65535)
                        throw std::invalid_argument("role or port");
                    const auto name = options.value("name", "Player");
                    auto servicePort = port.get<std::uint16_t>();
                    bool started = false;
                    if (server || mode == "host")
                    {
                        const auto hosting = session::Hosting::Parse(options);
                        if (server)
                            dedicated.emplace(campaign::ServerPolicy::Parse(options));
                        started = Network.Host(address, servicePort, name, hosting);
                    }
                    else if (options.contains("invite"))
                    {
                        const auto link = session::Invitation::Parse(options.at("invite").get<std::string>());
                        if (!link || options.contains("access"))
                            throw std::invalid_argument("invite");
                        address = link->Server.Text();
                        servicePort = link->Server.Port;
                        started = Network.Join(*link, name);
                    }
                    else
                    {
                        if (options.value("access", "lan") != "lan" || options.contains("advertise") || options.contains("advertise_port"))
                            throw std::invalid_argument("access");
                        started = Network.Start(Role::Guest, address, servicePort, name);
                    }
                    if (!started)
                    {
                        foundry::Logger::Warn("multiplayer: cannot open session, check the address, port, credentials and ban file");
                        return;
                    }
                    if (server || mode == "host")
                        Settings.Publish(Network, rules);
                    lobby.Name = ui::Caption(options.value("name", "Player"));
                    if (mode == "guest")
                        lobby.Address = address;
                    lobby.Port = std::to_string(servicePort);
                    foundry::Logger::Info("multiplayer: {} {}:{}", mode, address, servicePort);
                    if (server && Network.GetInvitation())
                        foundry::Logger::Info("multiplayer: type invite on the server console for the connection link");
                }
                catch (const std::exception&)
                {
                    // JSON diagnostics can include the entire private invitation.
                    foundry::Logger::Warn("multiplayer: check session.json, invalid configuration");
                }
            }

            /// Services packets on the title thread, including in the front end.
            void Update()
            {
                if (const auto* installation = validation.Refresh())
                {
                    if (Network.GetRoom().Mode != Role::Offline)
                        foundry::Logger::Warn("multiplayer: loaded packages changed, leaving session");
                    Network.SetInstallation(*installation);
                    if (!configuration.empty())
                    {
                        Configure(configuration);
                        configuration.clear();
                    }
                }
                const auto mode = Network.GetRoom().Mode;
                if (!Network.GetRoom().IsDedicatedServer())
                    dedicated.reset();
                if (mode == Role::Host || mode == Role::Guest)
                {
                    if (!background)
                        background.emplace(foundry::GetRuntime().GetFeatures());
                }
                else
                {
                    background.reset();
                    if (mode == Role::Offline && !members)
                    {
                        share.StopWatching();
                        if (share.Pending() || share.IsSharing())
                            share.Stop();
                        return;
                    }
                }
                using namespace std::chrono;
                const auto now = static_cast<std::uint64_t>(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
                const bool sample = Network.IsSampleDue(now);
                if (sample)
                    local = sampler.Sample();
                if (dedicated)
                    dedicated->Update(Network, local, now);
                if (Pause.HasMenu() || Pause.IsLocked() || lobby.Chat.Visible())
                    local.Stance &= ~Player::Using;
                Effects.Prepare(local);
                if (mode == Role::Guest && !Missions.Attached(Network, local))
                    local.Joining = 1;
                Network.BeginFrame(now, local);
                if (const auto* feedback = Network.GetFeedback())
                {
                    Effects.GetLife().Apply(*feedback, local);
                    Effects.GetTravel().Confirm(feedback->WaitingUnit());
                }
                if (const auto step = Network.TakeCorrection(); step && sampler.Correct(*step, local))
                {
                    Network.Corrected(*step);
                    if (step->Placement)
                    {
                        local.Waiting = 0;
                        Effects.Placed();
                    }
                }
                Settings.Update(Network);
                Supplies.Update(Network, local);
                Reserves.SetOverride(Settings.Unlimited());
                Pause.Update(Network, local);
                if (mode != Role::Guest || Network.EquipmentForLoad())
                    Missions.Update(Network, local, now);
                if (!dedicated)
                    lobby.Update();
                simulation.Update(local, now);
                Characters.Update(local, now, sample);
                Shots.Update(local);
                Effects.Update(local, now, !Pause.HasMenu() && !Pause.IsLocked() && !lobby.Chat.Visible() && !backpack.Visible());
                if (mode == Role::Guest)
                {
                    auto pad = campaign::PlayerSampler::Input(local, Pause.HasMenu() || Pause.IsLocked());
                    Effects.GetLife().ApplyInput(pad);
                    if (lobby.Chat.Visible())
                    {
                        // A player typing is still in the world. Keep their
                        // facing and stance without forwarding actions or stick input.
                        using protocol::Controls;
                        pad.Strafe = pad.Forward = 0;
                        pad.Buttons &= Controls::Crouch | Controls::Suppressor | Controls::Menu;
                    }
                    Network.SetControls(pad);
                    const auto reload = (pad.Buttons & protocol::Controls::Reload) ? pad.Weapon : std::uint8_t{};
                    if (reload && reload != reloading)
                        Network.RequestAction(protocol::Action::Reload, reload);
                    reloading = reload;
                }
                Supplies.Synchronize(Network, local, Effects.GetItems().Transferring());
                if (dedicated)
                {
                    radio.Update(Network, false);
                    Network.EndFrame();
                    return;
                }
                const auto room = Network.GetRoom();
                auto& scenes = foundry::GetRuntime().GetScenes();
                if (hud && !scenes.Contains(hud))
                    hud = nullptr;
                const auto* game = black::Game::Get();
                lobby.Chat.Update(room.Local < Capacity && local.Ready && game && game->IsInMission() && !game->Next && !game->Paused && !Pause.HasMenu() && !backpack.Visible());
                if (const auto item = backpack.Update(!lobby.Chat.Visible() && room.Local < Capacity && local.Playing && !local.Down && game && !game->Next && !game->Paused && !Pause.HasMenu() && !Pause.IsLocked(), Effects.GetItems().Status()))
                    Effects.GetItems().Drop(*item);
                const bool connected = room.Local < Capacity && (room.Members != (1u << room.Local) || local.Down);
                const bool retrying = room.Mode == Role::Guest && room.Local == Unassigned;
                const bool playing = (connected || retrying) && local.Ready &&
                                     game && game->IsInMission() && !game->Next && !game->Paused && (!game->Stalled || local.Waiting) &&
                                     game->MissionState.Phase.Get() != &game->Failed && game->MissionState.Phase.Get() != &game->Ending &&
                                     (local.Waiting || local.Down || foundry::GetRuntime().GetFeatures().GetInterface().GetHUD().IsPlayerHUDShown()) && !scenes.CapturesInput();
                radio.Update(Network, playing && !Pause.HasMenu() && !Pause.IsLocked() && !backpack.Visible() && !lobby.Chat.Visible(), Effects.GetLife().GetSpectator().GetView());
                const bool menu = !game || !game->IsInMission() || Pause.HasMenu();
                share.Update(!game || (!game->Next && (menu || Effects.GetLife().Watching() < Capacity)), menu);
                Network.EndFrame();
                const bool visible = !Pause.HasMenu() && !lobby.Chat.Visible() && (Pause.IsLocked() || playing);
                if (!hud && visible)
                    hud = &scenes.Push<ui::HUD>(Network, Effects.GetLife(), Characters, Pause, radio.GetStatus(), backpack.GetArt());
                else if (hud && !visible)
                {
                    scenes.Remove(*hud);
                    hud = nullptr;
                }
                if (room.Members != members || room.Error != joinError)
                {
                    members = room.Members;
                    joinError = room.Error;
                    foundry::Logger::Info("multiplayer: slot {} members {:#04x} admission {}", room.Local, members, room.Mode == Role::Guest && room.Local == Unassigned ? ui::Admission(joinError) : "OK");
                }
            }

        private:
            std::unique_ptr<foundry::I18n::Source> texts; ///< Owned until all lobby and input callbacks are gone.
            session::Validation validation;               ///< Tracks changes since the last admission.
            std::filesystem::path configuration;          ///< Consumed after the loader finishes startup.

        public:
            campaign::Pause Pause;                                                              ///< Host simulation lock and guest menus.
            campaign::RoomSettings Settings;                                                    ///< Rules elected by the host.
            campaign::Ammunition Reserves;                                                      ///< Shared reserve and HUD decisions.
            campaign::Progression Missions;                                                     ///< Guest mission transitions.
            session::Session Network;                                                           ///< Shared service.
            ui::RadioControl radio;                                                             ///< Mission voice never owns the game mix.
            ui::ScreenShare share = { Network, radio };                                         ///< User-selected media for this room.
            foundry::events::EventBus::Subscription debugMenu;                                  ///< Block offline debug tools throughout guest admission and play.
            campaign::Actors Characters = { Network, Settings };                                ///< Native partner and AI controllers.
            campaign::Armory Supplies = { Settings, Characters.GetWeaponLibrary() };            ///< Server equipment balances.
            campaign::Combat Shots = { Network, Characters, Supplies };                         ///< Native shot replay.
            campaign::WorldEvents Effects = { Network, Characters, Shots, Settings, Supplies }; ///< Host-confirmed world events.
            /// Lifetime of the native results-page extension.
            foundry::events::EventBus::Subscription results = foundry::GetRuntime().GetEvents().Subscribe<foundry::ui::PageSceneMade>([this](auto& page)
            {
                ui::MissionResults(page, Effects.GetScores(), Network.GetRoom());
            });

#if defined(MULTIPLAYER_SCENARIOS)
            std::optional<tests::Scenario> Probe; ///< Private debugger test driver.
#endif

        private:
            std::optional<foundry::BackgroundActivity> background;                                                       ///< Keep the session alive when the window loses focus.
            campaign::Simulation simulation = { Network, Characters, Supplies, Effects.GetLife(), Effects.GetTravel() }; ///< Server controllers.
            ui::Backpack backpack;                                                                                       ///< In-world item inspection and sharing.
            ui::HUD* hud = nullptr;                                                                                      ///< Scene stack owns the party overlay.
            ui::Lobby lobby = { Network, Effects.GetLife(), Settings, radio, share };                                    ///< Native multiplayer pages.
            std::optional<campaign::Dedicated> dedicated;                                                                ///< Unattended retail mission driver.
            campaign::PlayerSampler sampler;                                                                             ///< Reads local state at the wire cadence.
            Player local;                                                                                                ///< Most recent sample.
            std::uint8_t reloading = 0;                                                                                  ///< Send one reliable reload press per action.
            SeatMask members = 0;                                                                                        ///< Last reported membership.
            JoinError joinError = JoinError::None;                                                                       ///< Last reported admission status.
        };

        /// Live between successful startup and reverse-order mod shutdown.
        std::unique_ptr<Campaign> Active;

        /// @param context Runtime services.
        /// @return Whether bFoundry can service this mod on the title thread.
        bool Start(foundry::ModContext& context)
        {
            if (context.Runner.Version != runner::Context::CurrentVersion || !context.Runner.Machine || Active)
                return false;
            foundry::Mod::Initialize(context);
            if (!black::Game::Current || !black::World::Current)
                return false;
            auto campaign = std::make_unique<Campaign>(context.Host.Release == foundry::host::Revision::USA ? USA : Europe, context);
#if defined(MULTIPLAYER_SCENARIOS)
            // Install the observer first so it sees the final arguments that
            // reach BLACK after the campaign hooks have run.
            campaign->Probe.emplace(campaign->Network, campaign->Effects, campaign->Supplies, context.Hooks);
#endif
            if (!campaign->Supplies.Install(context.Hooks, campaign->Network) || !campaign->Reserves.Install(context.Hooks) || !campaign->Pause.Install(context.Hooks) || !campaign->Missions.Install(context.Hooks, campaign->Network) || !campaign->Characters.Install(context.Hooks, campaign->Effects.GetLife()) || !campaign->Shots.Install(context.Hooks) || !campaign->Effects.Install(context.Hooks))
            {
                foundry::Logger::Warn("multiplayer: required campaign bindings unavailable");
                return false;
            }
            if (!foundry::GetRuntime().GetFrameEnd().Add("multiplayer", []
            {
                if (Active)
                {
                    Active->Update();
#if defined(MULTIPLAYER_SCENARIOS)
                    Active->Probe->Observe();
#endif
                }
            }))
                return false;
            Active = std::move(campaign);
            return true;
        }

        /// Releases all sessions after dependent mods have stopped.
        void Stop()
        {
            Active.reset();
        }
    }
}

/// @param version Requested bFoundry ABI.
/// @return Module callbacks or null on an ABI mismatch.
FOUNDRY_EXPORT const foundry::ModModule* FoundryQueryMod(std::uint32_t version)
{
    static constexpr foundry::ModModule Module = { foundry::ModABIVersion, sizeof(foundry::ModModule), &multiplayer::Start, &multiplayer::Stop, FOUNDRY_MOD_NAMESPACE };
    return version == Module.Version ? &Module : nullptr;
}
