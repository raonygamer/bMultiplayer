#include <multiplayer/campaign/Spectator.hpp>

#include <multiplayer/campaign/Actors.hpp>
#include <multiplayer/campaign/Player.hpp>

#include <foundry/Logger.hpp>
#include <foundry/black/Display.hpp>

#include <algorithm>
#include <cmath>

namespace multiplayer::campaign
{
    namespace
    {
        /// @param a First axis.
        /// @param b Second axis.
        /// @return Axis perpendicular to both inputs.
        Vector Cross(const Vector& a, const Vector& b)
        {
            return { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
        }

        /// @param axis Direction to normalize in place.
        /// @return Whether the direction can be used as a camera axis.
        bool Normalize(Vector& axis)
        {
            const float length = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
            if (!(length > .01f && length < 2.f))
                return false;
            for (auto& part : axis)
                part /= length;
            return true;
        }
    }

    bool Spectator::Install(foundry::HookGroup& hooks)
    {
        using namespace black;
        if (!GameCamera::Update || !DrawList::Draw || !Display::Current)
            return false;
        hooks.HookFunction(GameCamera::Update, [this](auto& original, GPointer<GameCamera> camera)
        {
            original(camera);
            const auto* display = target < Capacity ? Display::Get() : nullptr;
            if (display && camera.Get() == &display->Camera)
                if (auto* frame = camera->GetFrame())
                    Place(*frame);
        });
        if (Character::Submit)
            hooks.HookFunction(Character::Submit, [this](auto& original, GPointer<Character> body, std::uint32_t flags)
            {
                // Keep the body in perception and combat even when a camera passes through it.
                const auto slot = body ? Actors::PartnerSlot(body->Object.Key) : Unassigned;
                if (slot != Unassigned)
                {
                    if (slot == target)
                        return;
                    const auto* display = Display::Get();
                    const auto* frame = display ? display->Camera.GetFrame() : nullptr;
                    if (frame)
                    {
                        const auto& eye = frame->World.Position.Direction;
                        const float x = eye[0] - body->Position[0];
                        const float y = eye[1] - body->Position[1];
                        const float z = eye[2] - body->Position[2];
                        const float height = body->Crouch ? 1.55f : 2.f;
                        if (y > -.15f && y < height && x * x + z * z < .42f * .42f)
                            return;
                    }
                }
                original(body, flags);
            });
        hooks.HookFunction(DrawList::Draw, [this](auto& original, GPointer<DrawList> list)
        {
            const auto* display = target < Capacity ? Display::Get() : nullptr;
            if (!display || list.Get() != &display->Viewmodel)
                original(list);
        });
        return true;
    }

    void Spectator::Place(black::CameraFrame& frame) const noexcept
    {
        for (auto* matrix : { &frame.Local, &frame.World })
        {
            matrix->Right.Direction = view[0];
            matrix->Up.Direction = view[1];
            matrix->Forward.Direction = view[2];
            matrix->Position.Direction = view[3];
        }
    }

    void Spectator::Update(API& network, const Player& local, std::uint64_t now)
    {
        const auto room = network.GetRoom();
        const auto living = [&](std::uint8_t slot)
        {
            const auto* player = network.GetPlayer(slot);
            return slot != room.Local && player && player->Ready && !player->Joining && !player->Down && player->Level == local.Level && player->Unit == local.Unit;
        };
        const auto buttons = PlayerSampler::Actions();
        const std::uint16_t pressed = buttons & ~held;
        held = buttons;
        constexpr unsigned Previous = 1u << 10;
        constexpr unsigned Next = 1u | (1u << 11);
        auto selected = target;
        if (!living(selected) || (pressed & (Previous | Next)))
        {
            const int step = pressed & Previous ? -1 : 1;
            int position = step > 0 ? -1 : 0;
            if (selected < Capacity)
                position = selected;
            selected = Unassigned;
            for (unsigned i = 0; i < Capacity; ++i)
            {
                position = (position + step + Capacity) % Capacity;
                if (living(static_cast<std::uint8_t>(position)))
                {
                    selected = static_cast<std::uint8_t>(position);
                    break;
                }
            }
        }
        const auto* player = network.GetPlayer(selected);
        if (!player)
            return Stop();
        auto camera = player->View;
        float distance = 0;
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            const float eye = camera[3][axis];
            if (!(std::abs(eye) < 100000.f && std::abs(eye - player->Feet[axis]) < 8.f))
                return Stop();
            if (!black::Character::Submit)
                camera[3][axis] += .35f * camera[2][axis];
            const float delta = camera[3][axis] - view[3][axis];
            distance += delta * delta;
        }
        if (selected == target && distance < 9.f)
        {
            const float blend = 1.f - std::exp(-.013f * static_cast<float>(now - last));
            for (unsigned row = 1; row < 4; ++row)
                for (unsigned axis = 0; axis < 3; ++axis)
                    camera[row][axis] = std::lerp(view[row][axis], camera[row][axis], blend);
        }
        if (!Normalize(camera[2]))
            return Stop();
        camera[0] = Cross(camera[1], camera[2]);
        if (!Normalize(camera[0]))
            return Stop();
        camera[1] = Cross(camera[2], camera[0]);
        if (target != selected)
            foundry::Logger::Info("multiplayer: spectating slot {}", selected);
        view = camera;
        target = selected;
        last = now;
    }

    void Spectator::Stop() noexcept
    {
        target = Unassigned;
        held = 0;
    }

    std::uint8_t Spectator::Target() const noexcept
    {
        return target;
    }
}
