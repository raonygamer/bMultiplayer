#include <multiplayer/campaign/Spectator.hpp>

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Player.hpp>

#include <foundry/Logger.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/Character.hpp>
#include <foundry/black/Display.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/display/FieldOfView.hpp>
#include <foundry/game/CodeSearch.hpp>
#include <foundry/game/CodeSite.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    namespace
    {
        /// The current camera has finished its view controllers and is about to build the frustum.
        ///
        /// @note USA 0x20348D loads Camera::FieldOfView from EBX. The same camera supplies the world
        ///       basis at 0x203518, the display projection at 0x20359A and the LOD eye at 0x1C5617.
        constexpr foundry::game::CodeSite CommitView = { { 0x0020348D }, "F3 0F 10 83 50 07 00 00 F3 0F 59 05 ? ? ? ? F3 0F 59 05" };
    }

    Spectator::Spectator(const Actors& characters, Sightline& cover) noexcept :
        actors(characters),
        sight(cover)
    {
    }

    bool Spectator::Install(foundry::HookGroup& hooks)
    {
        using namespace black;
        if (!Camera::Current || !DrawList::Draw || !Display::Current ||
            !foundry::game::Present(foundry::game::CodeSearch(*foundry::GetRunner().Machine), "spectator camera", std::array{ CommitView }))
            return false;
        hooks.HookInstruction(CommitView.Address, [this](bjit::hook::InstructionContext& cpu)
        {
            if (target >= Capacity)
                return;
            const GPointer<black::Camera> lens(cpu.GetRegister(bjit::guest::Register::EBX));
            const auto* display = Display::Get();
            if (!display || !lens || lens.Get() != black::Camera::Get() || !lens->Active || display->Camera.Target.Get() != &lens->View)
                return;
            lens->Orientation = FollowCamera::GetOrientation(view);
            std::ranges::copy(view[3], lens->Position.begin());
            lens->FieldOfView = static_cast<float>(foundry::display::GetFieldOfView());
        });
        hooks.HookFunction(DrawList::Draw, [this](auto& original, GPointer<DrawList> list)
        {
            const auto* display = target < Capacity ? Display::Get() : nullptr;
            if (!display || list.Get() != &display->Viewmodel)
                original(list);
        });
        return true;
    }

    void Spectator::Update(API& network, black::World& world, const Player& local, std::uint64_t now, bool controls)
    {
        const auto room = network.GetRoom();
        std::array<std::uint8_t, Capacity> alive;
        unsigned count = 0;
        unsigned index = Capacity;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto* player = network.GetPlayer(slot);
            if (slot == room.Local || !player || !player->Ready || !player->InMission || player->Joining || player->Down || player->Level != local.Level || player->Unit != local.Unit)
                continue;
            if (slot == target && member == network.GetParticipant(slot))
                index = count;
            alive[count++] = slot;
        }
        if (!count)
            return Stop();
        multiple = count > 1;
        const auto buttons = PlayerSampler::Actions();
        const std::uint16_t pressed = enabled && controls ? buttons & ~held : 0;
        held = buttons;
        enabled = controls;
        constexpr unsigned Previous = 1u << 10;
        constexpr unsigned Next = 1u | (1u << 11);
        constexpr unsigned CameraButton = 1u << 7;
        if (pressed & CameraButton)
            camera.Cycle();
        if (index == Capacity)
            index = 0;
        else if (pressed & Previous)
            index = (index + count - 1) % count;
        else if (pressed & Next)
            index = (index + 1) % count;

        const auto selected = alive[index];
        const auto id = network.GetParticipant(selected);
        const auto* player = network.GetPlayer(selected);
        if (!player)
            return Stop();
        const auto* pose = actors.Presentation(selected);
        auto eye = pose ? pose->View : Joint::View(player->Yaw, player->Pitch);
        if (!pose)
            eye.Position = player->View[3];
        const auto& feet = pose ? pose->Feet : player->Feet;
        float jump = 0;
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            const float value = eye.Position[axis];
            if (!(std::abs(value) < 32768.f && std::abs(value - feet[axis]) < 8.f))
                return Stop();
            const float delta = value - pivot[axis];
            jump += delta * delta;
        }
        const bool changed = selected != target || member != id;
        const bool cut = changed || jump > 9.f || now - last > 250;
        // A death can stop the local weapon update before it releases ADS
        // (USA 0x1BB265). Only clear the spectator's own frozen sight.
        auto& carried = world.Local.Carried;
        carried.Zoom = 1.f;
        if (const auto weapon = carried.Weapon; weapon && weapon->Owner.Get() == &world.Local)
        {
            weapon->Aiming = 0;
            weapon->Stage = 0;
            weapon->ScopeReady = 0;
        }
        auto placed = eye;
        // A render pose can arrive one tick after the player's view.
        // Preserve the chosen shoulder while the remote rig catches up.
        if (black::Character::Submit)
            placed = camera.Advance(eye, static_cast<float>(now - last), cut, [&](const Vector& from, const Vector& to)
            {
                black::WorldHit obstacle{};
                if (sight.Clear(world, from, to, &obstacle))
                    return 1.f;
                return std::min(obstacle.Fraction, .9999f);
            });
        view = { placed.Right, placed.Up, placed.Forward, placed.Position };
        if (!hidden)
            hidden.emplace();
        if (changed)
            foundry::Logger::Info("multiplayer: spectating slot {}", selected);
        pivot = eye.Position;
        target = selected;
        member = id;
        last = now;
    }

    void Spectator::Stop() noexcept
    {
        hidden.reset();
        target = Unassigned;
        enabled = multiple = false;
        held = 0;
        member = 0;
    }

    std::uint8_t Spectator::Target() const noexcept
    {
        return target;
    }
}
