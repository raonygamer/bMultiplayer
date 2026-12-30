#include <multiplayer/session/Session.hpp>

#include <multiplayer/campaign/Health.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace multiplayer::session
{
    using namespace protocol;

    void Session::ResetAttempt(const Player& sample) noexcept
    {
        prediction = {};
        if (room.Mode == Role::Guest)
            peers[0].Pressed = false;
        if (room.Mode != Role::Host)
            return;
        if (sample.Ready && !++attempt)
            ++attempt;
        for (std::uint8_t slot = 1; slot < Capacity; ++slot)
        {
            auto& peer = peers[slot];
            const auto name = peer.Pose.Name;
            peer.Pose = {};
            peer.Pose.Name = name;
            peer.Command = {};
            peer.Buttons = {};
            peer.Interactions = {};
            peer.Count = peer.Cursor = 0;
            peer.Placement = peer.Helper = 0;
            peer.Health = 0;
            peer.Checkpoint = false;
            peer.Rescue = Unassigned;
            peer.ReadyToSpawn = false;
            peer.Steps.First = peer.Steps.End;
            peer.PoseChanged = true;
        }
    }

    void Session::SetHealth(std::uint8_t slot, float health) noexcept
    {
        if (!GetPlacement(slot) || !(health >= 0 && health <= 1200))
            return;
        auto& peer = peers[slot];
        if (peer.Pose.Down)
            return;
        peer.Health = health;
        const auto previous = peer.Pose.Gauge;
        peer.Pose.Gauge.SetHealth(health / campaign::Health::AtPercent(peer.Pose.Difficulty, 100));
        if (previous.Value != peer.Pose.Gauge.Value)
            peer.PoseChanged = true;
        if (health)
            return;
        peer.Checkpoint = false;
        peer.Helper = 0;
        peer.Rescue = Unassigned;
        peer.Buttons = {};
        peer.Interactions = {};
        peer.Count = peer.Cursor = 0;
        peer.Pose.Down = 1;
        peer.Pose.Waiting = 0;
        peer.Pose.Playing = 0;
        peer.Pose.Weapon = 0;
        peer.Pose.Stance &= Player::ImpactReports;
        peer.Pose.Speed = 0;
        peer.Pose.Movement = {};
        peer.PoseChanged = true;
        peer.Steps.First = peer.Steps.End;
    }

    void Session::AllowRevival(std::uint8_t slot, std::uint8_t helper, bool checkpoint) noexcept
    {
        const auto* player = GetPlayer(helper);
        if (!GetPlacement(slot) || !peers[slot].Pose.Down || !player || player->Down || player->Joining ||
            !player->Ready || player->Level != peers[0].Pose.Level || player->Unit != peers[0].Pose.Unit)
            return;
        peers[slot].Rescue = helper;
        peers[slot].Checkpoint = checkpoint;
        peers[slot].Helper = peers[helper].ID;
    }

    std::uint8_t Session::Rescuer(std::uint8_t slot) const noexcept
    {
        if (GetPlacement(slot))
        {
            const auto& peer = peers[slot];
            const auto* helper = GetPlayer(peer.Rescue);
            if (peer.Pose.Down && helper && helper->Ready && !helper->Down && !helper->Joining &&
                helper->Unit == peers[0].Pose.Unit && peer.Helper == GetParticipant(peer.Rescue))
                return peer.Rescue;
        }
        return Unassigned;
    }

    std::uint32_t Session::GetPlacement(std::uint8_t slot) const noexcept
    {
        return room.Mode == Role::Host && slot && slot < Capacity && peers[slot].ID ? peers[slot].Placement : 0;
    }

    bool Session::NeedsSpawn(std::uint8_t slot) const noexcept
    {
        return room.Mode == Role::Host && slot && slot < Capacity && peers[slot].ID && peers[slot].ReadyToSpawn &&
               !peers[slot].Placement && peers[slot].Pose.Ready && peers[0].Pose.Ready;
    }

    bool Session::Deploy(std::uint8_t slot, const Vector& point, float yaw) noexcept
    {
        if ((!GetPlacement(slot) && !NeedsSpawn(slot)) || (peers[slot].Pose.Down && Rescuer(slot) == Unassigned) ||
            !(std::abs(yaw) <= 180.f) || !std::ranges::all_of(point, [](float value)
        {
            return std::abs(value) < 32768.f;
        }))
            return false;
        auto& peer = peers[slot];
        if (!peer.Pose.Down)
            peer.Checkpoint = false;
        if (!++peer.Placement)
            ++peer.Placement;
        peer.Helper = 0;
        peer.Rescue = Unassigned;
        peer.ReadyToSpawn = false;
        peer.Buttons = {};
        // TakeItem rejects stale contacts after a relocation. Retain receipts
        // for contacts the server already granted before separating two bodies.
        peer.Count = peer.Cursor = 0;
        peer.Pose.Playing = peer.Pose.Down = peer.Pose.Joining = 0;
        peer.Pose.Waiting = 0;
        peer.Pose.Stance = Player::ImpactReports;
        peer.Pose.Feet = point;
        peer.Pose.Yaw = yaw;
        peer.Pose.Pitch = peer.Pose.Speed = 0;
        peer.Pose.Movement = {};
        peer.Pose.View = {};
        peer.Pose.View[3] = point;
        peer.PoseChanged = true;
        peer.Steps.First = peer.Steps.End;
        return true;
    }

    void Session::Resolve(std::uint8_t slot, const Player& body) noexcept
    {
        if (!GetPlacement(slot) || peers[slot].Pose.Down)
            return;
        auto& peer = peers[slot];
        auto& pose = peer.Pose;
        pose.Feet = body.Feet;
        pose.View = body.View;
        pose.Yaw = body.Yaw;
        pose.Pitch = body.Pitch;
        pose.Movement = body.Movement;
        pose.Speed = body.Speed;
        pose.Stance = body.Stance | Player::ImpactReports;
        pose.Playing = body.Playing;
        pose.NextActive = peers[0].Pose.NextActive;
        pose.Waiting = body.Waiting == pose.Unit + 1 ? body.Waiting : 0;
        pose.Weapon = body.Weapon;
        peer.PoseChanged = true;
        auto& path = peer.Steps;
        if (path.End == path.First || path.Points[(path.End - 1) % path.Points.size()] != pose.Feet)
        {
            path.Points[path.End++ % path.Points.size()] = pose.Feet;
            if (path.End - path.First > path.Points.size())
                ++path.First;
        }
    }
}
