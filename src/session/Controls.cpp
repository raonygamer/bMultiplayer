#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::session
{
    using namespace protocol;

    namespace
    {
        /// Stop applying held movement and interaction if input delivery stops.
        constexpr std::uint64_t HoldTime = 150;
    }

    void Session::SetControls(const Controls& pad) noexcept
    {
        controls = pad;
    }

    const Controls* Session::GetControls(std::uint8_t slot) const noexcept
    {
        if (!GetPlacement(slot))
            return nullptr;
        const auto& peer = peers[slot];
        const auto& input = peer.Command;
        const auto& host = peers[0].Pose;
        if (!host.Ready || peer.Pose.Down || peer.Pose.Joining || GetSampleAge(slot) > HoldTime ||
            input.Phase != Readiness::Active || input.Load != peer.Pose.Load || input.Unit != host.Unit ||
            input.Placement != peer.Placement || input.Attempt != attempt)
            return nullptr;
        return &input.Pad;
    }

    void Session::SendControls()
    {
        if (!sentName)
        {
            const auto length = std::string_view(nickname.data()).size();
            std::copy_n(nickname.begin(), length, outgoing.begin());
            sentName = Transmit(0, Kind::Name, length);
        }
        const auto& local = peers[room.Local].Pose;
        const auto& host = peers[0].Pose;
        const auto receipts = traffic[0].GetReceipts();
        Input input;
        input.Attempt = attempt;
        input.Load = local.Load;
        input.Token = receipts.Token;
        input.Next = receipts.Next;
        input.Shots = receipts.Shots;
        input.World = receipts.World;
        if (local.InMission || local.Joining)
            input.Phase = Readiness::Loading;
        if (local.Joining != 1 && host.Ready && local.Ready && local.Level == host.Level && local.Difficulty == host.Difficulty)
        {
            input.Phase = local.Joining ? Readiness::Baseline : Readiness::Active;
            input.Placement = prediction.GetPlacement();
            input.Unit = local.Unit;
            input.Pad = controls;
        }
        Write(outgoing, 0, input);
        if (Transmit(0, Kind::Controls, sizeof(input)) && input.Phase == Readiness::Active && input.Placement)
            prediction.Record(sequence, local.Feet);
    }

    void Session::AcceptControls(std::uint8_t slot, std::uint32_t serial, const Input& input) noexcept
    {
        auto& peer = peers[slot];
        if (peer.Sample && !IsNewer(serial, peer.Serial))
            return;
        auto& pose = peer.Pose;
        auto& channel = traffic[slot];
        const auto& host = peers[0].Pose;
        peer.Sample = true;
        peer.Serial = serial;
        peer.PoseChanged = true;
        peer.Command = {};
        if (!host.Ready)
        {
            peer.Sampled = now;
            pose.InMission = input.Phase != Readiness::Lobby;
            pose.Joining = pose.InMission;
            return;
        }
        if (input.Attempt != attempt)
            return;
        if (input.Phase < Readiness::Baseline)
        {
            // Loading is never permission to discard or respawn an existing body.
            if (!pose.Ready)
            {
                pose.Joining = 1;
                pose.InMission = input.Phase == Readiness::Loading;
                peer.Sampled = now;
            }
            return;
        }
        if (!pose.Ready)
        {
            if (input.Unit != host.Unit)
                return;
            pose.Load = input.Load;
            pose.Level = pose.LoadLevel = host.Level;
            pose.Difficulty = host.Difficulty;
            pose.Stage = host.Stage;
            pose.Unit = host.Unit;
            pose.Variant = host.Variant;
            pose.BonusM16A2 = host.BonusM16A2;
            pose.InMission = pose.Ready = 1;
            pose.Joining = 2;
            pose.Stance = Player::ImpactReports;
        }
        if (input.Load != pose.Load || input.Placement != peer.Placement)
            return;
        channel.Acknowledge({ input.Token, input.Next, input.Shots, input.World });
        if (input.Unit != host.Unit || input.Phase != Readiness::Active)
            return;
        peer.Sampled = now;
        peer.Command = input;
        if (!peer.Placement && channel.Mission.Confirmed(channel.Remote))
            peer.ReadyToSpawn = true;
    }

    void Session::SendFeedback(std::uint8_t slot)
    {
        const auto& peer = peers[slot];
        const auto& host = peers[0].Pose;
        const auto& pose = peer.Pose;
        Write(outgoing, 0, Feedback{ attempt, peer.Placement, peer.Serial, pose.Feet, pose.Yaw, host.Load, pose.Load, host.Unit, pose.Down });
        Transmit(slot, Kind::Correction, sizeof(Feedback));
    }

    void Session::Correct(std::uint32_t serial, const Feedback& update) noexcept
    {
        const auto& local = peers[room.Local].Pose;
        const auto& host = peers[0].Pose;
        if (!host.Ready || host.Load != update.Host || host.Unit != update.Unit ||
            (receivedFeedback && !IsNewer(serial, feedbackSerial)))
            return;
        receivedFeedback = true;
        feedbackSerial = serial;
        if (update.Attempt != attempt)
        {
            attempt = update.Attempt;
            prediction = {};
            feedback.reset();
        }
        if (local.Ready && !local.Joining && !local.Down && local.Level == host.Level &&
            local.Unit == update.Unit && local.Load == update.Guest)
            feedback = update;
    }

    std::optional<Correction> Session::TakeCorrection() noexcept
    {
        const auto current = std::exchange(feedback, std::nullopt);
        if (!current)
            return {};
        return prediction.Compare(*current);
    }

    void Session::Corrected(const Correction& step) noexcept
    {
        if (room.Mode != Role::Guest || room.Local >= Capacity)
            return;
        prediction.Applied(step);
        auto& local = peers[room.Local].Pose;
        if (step.Placement)
        {
            local.Feet = step.Point;
            local.Yaw = step.Yaw;
        }
        else
            for (unsigned i = 0; i < local.Feet.size(); ++i)
                local.Feet[i] += step.Point[i];
    }
}
