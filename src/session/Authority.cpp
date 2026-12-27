#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <cmath>
#include <utility>

namespace multiplayer::session
{
    using namespace protocol;

    void Session::Incapacitate(std::uint8_t slot) noexcept
    {
        if (room.Mode != Role::Host || !slot || slot >= Capacity || !GetPlayer(slot))
            return;
        auto& peer = peers[slot];
        if (!peer.Pose.Ready || peer.Pose.Joining || peer.Fallen)
            return;
        peer.Fallen = true;
        peer.Released = false;
        peer.Pose.Down = 1;
        peer.Pose.Weapon = 0;
        peer.Pose.Stance &= Player::ImpactReports;
        peer.PoseChanged = true;
        peer.Steps.First = peer.Steps.End;
    }

    void Session::AllowRevival(std::uint8_t slot) noexcept
    {
        if (room.Mode == Role::Host && slot && slot < Capacity && peers[slot].ID && peers[slot].Fallen)
            peers[slot].Released = true;
    }

    bool Session::AllowPlacement(std::uint8_t slot, const Vector& point) noexcept
    {
        if (room.Mode != Role::Host || slot == 0 || slot >= Capacity || !peers[slot].ID || !peers[0].Pose.Ready ||
            !std::ranges::all_of(point, [](float value)
        {
            return std::abs(value) < 32768.f;
        }))
            return false;
        auto& peer = peers[slot];
        peer.Destination = point;
        peer.Expires = now + 1500;
        return true;
    }

    bool Session::AcceptPosition(std::uint8_t slot, const Player& sample)
    {
        const auto& serverPose = peers[0].Pose;
        // Loading and baseline acknowledgement must work before spawn. These
        // states never seed the movement allowance or a character's swept path.
        if (!sample.Ready || sample.Joining)
            return true;
        if (!serverPose.Ready || sample.Level != serverPose.Level || sample.Difficulty != serverPose.Difficulty || sample.Unit > serverPose.Unit)
            return false;
        auto& peer = peers[slot];
        if (peer.Fallen && !peer.Released && !sample.Down)
            return false;
        auto& motion = peer.Motion;
        if (peer.Expires && now <= peer.Expires && Movement::Near(peer.Destination, sample.Feet, 2.f))
        {
            peer.Expires = 0;
            motion.Place(sample.Feet, now);
            peer.Steps.First = peer.Steps.End;
            return true;
        }
        if (!motion.IsPlaced())
        {
            if (sample.Unit != serverPose.Unit)
                return true;
            motion.Place(serverPose.Feet, now);
        }
        if (motion.Step(sample.Feet, now))
            return true;

        // A native rally or revive can deliberately move a player a long way.
        // Only a living teammate in this same unit provides a landing site.
        if (now >= peer.Regroup && !sample.Down)
        {
            for (std::uint8_t i = 0; i < Capacity; ++i)
            {
                const auto* helper = GetPlayer(i);
                if (i == slot || !helper || !helper->Ready || helper->Joining || helper->Down || helper->Level != sample.Level ||
                    helper->Unit != sample.Unit || GetSampleAge(i) > 250 || !Movement::Near(helper->Feet, sample.Feet, 4.f))
                    continue;
                motion.Place(sample.Feet, now);
                peer.Regroup = now + 1800;
                peer.Steps.First = peer.Steps.End;
                return true;
            }
        }
        if (now >= peer.Corrected && sample.Unit == serverPose.Unit && !sample.Down)
        {
            outgoing[0] = sample.Level;
            outgoing[1] = sample.Unit;
            outgoing[2] = serverPose.Load;
            outgoing[3] = sample.Load;
            Write(outgoing, 4, motion.GetPosition());
            Write(outgoing, 16, sample.Feet);
            if (Transmit(slot, Kind::Correction, 28))
                peer.Corrected = now + 250;
        }
        return false;
    }

    void Session::Correct(Bytes body) noexcept
    {
        const auto& local = peers[room.Local].Pose;
        const auto& host = peers[0].Pose;
        if (room.Mode != Role::Guest || !local.Ready || !host.Ready || local.Joining || local.Down ||
            local.Level != body[0] || local.Unit != body[1] || host.Load != body[2] || local.Load != body[3])
            return;
        // A delayed correction must not undo an intervening placement or rescue.
        if (Movement::Near(local.Feet, Read<Vector>(body, 16), 4.f))
            correction = Read<Vector>(body, 4);
    }

    std::optional<Vector> Session::TakeCorrection() noexcept
    {
        return std::exchange(correction, std::nullopt);
    }
}
