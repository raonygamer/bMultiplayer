#include <multiplayer/campaign/Player.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/Logger.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/Muzzle.hpp>
#include <foundry/black/Physics.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/input/controls/ControllerPorts.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace multiplayer::campaign
{
    std::uint16_t PlayerSampler::Actions() noexcept
    {
        const auto* game = black::Game::Get();
        const auto pads = black::PadSampler::Current ? *black::PadSampler::Current : nullptr;
        if (!game || !game->Pad || !pads)
            return 0;
        for (unsigned port = 0; port < pads->Ports.size(); ++port)
            if (&pads->Ports[port] == game->Pad.Get())
                return foundry::input::ControllerPorts::GetActions(port);
        return 0;
    }

    void PlayerSampler::Correct(const Vector& position, Player& local)
    {
        using namespace black;
        auto* world = World::Get();
        if (!Character::Place || !world || world->LoadState != UnitSlot::Ready || world->Transition ||
            local.Unit != world->Unit || local.Level != world->Level || world->Local.LifeState != Character::Alive)
            return;
        const auto allocation = foundry::GAllocator::Allocate(sizeof(Vector4) + 15);
        if (!allocation)
            return;
        const GPointer<Vector4> point((allocation.GetAddress() + 15) & ~15u);
        *point = { position[0], position[1], position[2], local.Yaw };
        auto& body = world->Local;
        Character::Place(GPointer<Character>::Of(&body), point);
        body.PreviousPosition = body.Position;
        foundry::GAllocator::Free(allocation);
        previous.Feet = position;
        local = Sample();
        foundry::Logger::Info("multiplayer: position corrected in unit {}", world->Unit);
    }

    Player PlayerSampler::Sample() noexcept
    {
        Player sample = {};
        sample.Load = previous.Load;
        sample.LoadLevel = previous.LoadLevel;
        const auto* game = black::Game::Get();
        sample.InMission = game && game->IsInMission() && !game->Next;
        const auto* world = sample.InMission ? black::World::Get() : nullptr;
        if (!world || world->LoadState != black::UnitSlot::Ready || world->Unit < 1 || world->Unit > 255)
        {
            previous = sample;
            return sample;
        }

        const auto current = world->Timer.Time;
        const bool loaded = !previous.Ready || previous.Level != world->Level || time > current;
        if (loaded)
            ++sample.Load;
        sample.LoadLevel = sample.Level = world->Level;
        sample.Ready = 1;
        sample.Playing = !game->Paused && !game->Stalled && game->MissionState.Phase.Get() != &game->Failed && game->MissionState.Phase.Get() != &game->Ending;
        sample.Unit = static_cast<std::uint8_t>(world->Unit);
        sample.Difficulty = static_cast<std::uint8_t>(game->Difficulty);
        sample.Stage = world->Stage ? world->Stage : game->Stage;
        sample.Variant = world->SilverWeapons;
        sample.BonusM16A2 = world->BonusM16A2;
        for (const auto& slot : world->Slots)
            if (slot.Resident == world->Unit + 1 && slot.Active)
                sample.NextActive = 1;
        if (world->Transition == 1 || world->Transition == 3)
            sample.Waiting = sample.Unit + 1;

        const auto& player = world->Local;
        sample.Stance = player.Crouch ? Player::Crouched : 0;
        const auto& view = player.View;
        sample.View = { view.Right.Direction, view.Up.Direction, view.Forward.Direction, view.Position.Direction };
        std::copy_n(player.Position.begin(), 3, sample.Feet.begin());
        sample.Down = player.LifeState == 2 || player.LifeState == 3;
        if (!sample.Down && sample.Playing && (Actions() & (1u << 2)))
            sample.Stance |= Player::Using;
        if (const auto weapon = player.Carried.Weapon; weapon && !sample.Down)
        {
            sample.Weapon = weapon->ID + 1;
            if (weapon->Suppressed)
                sample.Stance |= Player::Suppressed;
            if (sample.Playing)
            {
                switch (player.FireRequest)
                {
                case black::AnimationRequest::Fire:
                    sample.Stance |= Player::Firing;
                    break;
                case black::AnimationRequest::Reload:
                    sample.Stance |= Player::Reloading;
                    break;
                case black::AnimationRequest::Throw:
                    sample.Stance |= Player::Throwing;
                    break;
                case black::AnimationRequest::Strike:
                    sample.Stance |= Player::Striking;
                    break;
                }
            }
        }
        constexpr float Degrees = 180.f / std::numbers::pi_v<float>;
        const auto& forward = view.Forward.Direction;
        sample.Yaw = std::atan2(forward[0], forward[2]) * Degrees;
        sample.Pitch = std::asin(std::clamp(forward[1], -1.f, 1.f)) * Degrees;
        const auto elapsed = current - time;
        if (!loaded && elapsed > 0 && elapsed <= .25f)
        {
            const auto x = sample.Feet[0] - previous.Feet[0];
            const auto z = sample.Feet[2] - previous.Feet[2];
            const auto distance = std::sqrt(x * x + z * z);
            if (distance > .001f && distance < 5.f)
            {
                sample.Movement = { x / distance, 0, z / distance };
                sample.Speed = std::min(distance / elapsed, 6.5f);
            }
        }
        time = current;
        previous = sample;
        return sample;
    }
}
