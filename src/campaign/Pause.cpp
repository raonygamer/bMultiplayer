#include <multiplayer/campaign/Pause.hpp>

#include <multiplayer/protocol/Packet.hpp>

#include <foundry/Runner.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <bjit/hook/Manager.hpp>

namespace multiplayer::campaign
{
    namespace
    {
        using foundry::GPointer;
        using foundry::game::CodeSite;

        /// Neutralize the gameplay read while leaving the front end's report intact.
        struct RestoreReport
        {
            black::PadReport& Target; ///< Shared controller sample.
            black::PadReport Saved;   ///< State before the look controller ran.

            /// Restore even on a title exception.
            ~RestoreReport()
            {
                Target = Saved;
            }
        };

        /// On a new Start press, BLACK rejects an already suspended world.
        constexpr CodeSite Start = { { 0x001F5F31 }, "8A 82 C8 10 02 00 84 C0 75 ? A1 ? ? ? ?" };
        /// Keep the front end's own guard before requesting the pause page.
        constexpr CodeSite CheckPage = { { 0x001F5F3B }, "A1 ? ? ? ? 8A 88 B8 16 00 00 84 C9 75 ? B8 01 00 00 00" };
        /// Release EBX and return without overwriting the front end's close request.
        constexpr CodeSite Handled = { { 0x001F5F5B }, "5B C3 CC CC" };

        /// @note After saving the mix, 0x122653 disables input and schedules PseMenu in
        ///       the weapon streamer's slot (0x1209CF). A live player needs that slot.
        constexpr CodeSite Stream = { { 0x00122653 }, "C7 86 24 39 00 00 01 00 00 00 C6 86 54 04 00 00 00" };
        /// Enter the native page group directly. bFoundry draws the pause pages.
        constexpr CodeSite Page = { { 0x0012266E }, "8B 0D ? ? ? ? 6A 04 51 B8 ? ? ? ? E8 ? ? ? ? C3" };

        /// @note EDX holds Game. BLACK handles pending pause/resume before stepping the clock.
        constexpr CodeSite Request = { { 0x0020D44B }, "8B 82 88 10 02 00 3B C1 0F 85 ? ? ? ? A1 ? ? ? ? 8D 98 C8 D3 00" };
        /// The menu branch needs only Game in EDI. It reloads the front end and clears the request.
        constexpr CodeSite Open = { { 0x0020D54F }, "8B 35 ? ? ? ? E8 ? ? ? ? C7 87 88 10 02 00 00 00 00 00 E9" };
    }

    bool Pause::Install(foundry::HookGroup& hooks)
    {
        constexpr std::array Sites = { Start, CheckPage, Handled, Stream, Page, Request, Open };
        if (!black::LookController::ReadInput || !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "campaign pause", Sites))
            return false;

        hooks.HookFunction(black::LookController::ReadInput, [this](auto& original, GPointer<black::LookController> controls)
        {
            if ((!dedicated && !menu && !locked) || !controls || !controls->Pad || !controls->Pad->Report)
                return original(controls);
            auto& report = *controls->Pad->Report;
            const RestoreReport restore{ report, report };
            report.Previous = {};
            report.Held = {};
            report.Strength = {};
            original(controls);
        });
        hooks.HookInstruction(Start.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (dedicated || menu)
                cpu.ContinueAt(Handled.Address);
            else if (owned && locked)
                cpu.ContinueAt(CheckPage.Address);
        });
        hooks.HookInstruction(Stream.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (menu)
                cpu.ContinueAt(Page.Address);
        });
        hooks.HookInstruction(Request.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            using bjit::guest::Register;
            if (!active && !owned)
                return;
            const foundry::GPointer<black::Game> game(cpu.GetRegister(Register::EDX));
            if (!game || !game->IsInMission() || game->Next)
            {
                owned = menu = false;
                return;
            }
            auto& request = game->PauseRequest;
            if (request == 2 && menu)
            {
                menu = false;
                if (!game->Paused)
                    request = 0;
            }
            if (locked)
            {
                if (!game->Paused)
                {
                    owned = true;
                    // If Start and the lock arrived together, enter the native
                    // pause once and let it open this player's local page.
                    const bool opening = !menu && request == 1 && game->ShowPause && !game->Stalled;
                    game->ShowPause = opening;
                    if (opening)
                        menu = true;
                    request = 1;
                    return;
                }
                if (request == 2)
                {
                    // A local menu was closed while the host is still paused.
                    owned = true;
                    game->ShowPause = 0;
                    request = 0;
                    return;
                }
            }
            else if (owned)
            {
                owned = false;
                if (game->Paused)
                    request = 2;
                return;
            }
            if (request != 1 || !game->ShowPause || (game->Paused && !owned) || game->Stalled)
                return;
            // Skip the clock and audio suspension. Keep BLACK's page group,
            // transitions, input routing, options and normal ClosePauseMenu.
            if (menu)
            {
                request = 0;
                return;
            }
            menu = true;
            cpu.GetRegister(Register::EDI) = game.GetAddress();
            cpu.ContinueAt(Open.Address);
        });
        return true;
    }

    bool Pause::Suspend(const Room& room) noexcept
    {
        if (room.Mode != Role::Host || room.GetLocalPlayer() >= Capacity)
            return false;
        auto* game = black::Game::Get();
        if (!game || !game->IsInMission() || game->Next || game->Paused || game->PauseRequest || game->Stalled ||
            game->MissionState.Phase.Get() == &game->Failed || game->MissionState.Phase.Get() == &game->Ending)
            return false;
        // 0x20D545 checks ShowPause after suspending the world. The host already
        // has the page open, so do not start another pause group or save the mix twice.
        game->ShowPause = 0;
        game->PauseRequest = 1;
        return true;
    }

    void Pause::Update(API& network, const Player& local)
    {
        const auto room = network.GetRoom();
        dedicated = room.IsDedicatedServer();
        const auto* game = black::Game::Get();
        const bool mission = local.Ready && game && game->IsInMission() && !game->Next &&
                             game->MissionState.Phase.Get() != &game->Failed && game->MissionState.Phase.Get() != &game->Ending;
        if (room.Mode == Role::Host && room.Members != 1)
        {
            const std::array<std::uint8_t, 3> status = { local.Level, local.Load, mission && game->Paused && (menu || game->ShowPause) };
            network.Publish(protocol::PauseChannel, status);
        }
        active = mission && (room.Mode == Role::Guest || room.Mode == Role::Host) && room.GetLocalPlayer() < Capacity;
        if (!active || owner != network.GetParticipant(0))
        {
            locked = menu = false;
            owner = network.GetParticipant(0);
        }
        if (!active || room.Mode != Role::Guest)
            return;

        // An expired sample during a network interruption is not a resume.
        const auto* host = network.GetSample(0);
        if (!host)
            return;
        if (!host->Ready || host->Level != local.Level)
        {
            locked = false;
            return;
        }
        if (const auto state = HostLock(network, *host))
            locked = *state;
    }

    std::optional<bool> Pause::HostLock(const API& network, const Player& host) noexcept
    {
        const auto state = network.GetValue(protocol::PauseChannel);
        if (state.size() != 3 || state[0] != host.Level || state[1] != host.Load || state[2] > 1)
            return std::nullopt;
        return state[2] != 0;
    }
}
