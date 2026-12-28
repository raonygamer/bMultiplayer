#include <multiplayer/session/Session.hpp>

#include <algorithm>
#include <utility>

namespace multiplayer::session
{
    using namespace protocol;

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
        if (!host.Ready || peer.Pose.Down || peer.Pose.Joining || GetSampleAge(slot) > InputLifetime ||
            input.Phase != Readiness::Active || input.Load != peer.Pose.Load || input.Unit != host.Unit ||
            input.Placement != peer.Placement || input.Attempt != attempt)
            return nullptr;
        return &input.Pad;
    }

    bool Session::RequestAction(Action action, std::uint8_t weapon)
    {
        if (room.Mode != Role::Guest || room.Local >= Capacity || (controls.Buttons & Controls::Menu))
            return false;
        const auto& local = peers[room.Local].Pose;
        const Press press = { attempt, prediction.GetPlacement(), local.Unit, action, weapon };
        if (!local.Ready || !local.Playing || local.Joining || local.Down || !press.Valid())
            return false;
        Write(outgoing, 0, press);
        if (!Transmit(0, Kind::Press, sizeof(press)))
            return false;
        peers[0].LastPress = sequence;
        peers[0].Pressed = true;
        return true;
    }

    void Session::AcceptPress(std::uint8_t slot, std::uint32_t serial, const Press& press) noexcept
    {
        auto& peer = peers[slot];
        if (peer.Pressed && !IsNewer(serial, peer.LastPress))
            return;
        peer.LastPress = serial;
        peer.Pressed = true;
        const auto* pad = GetControls(slot);
        if (!pad || (pad->Buttons & Controls::Menu) || !peers[0].Pose.Playing ||
            press.Attempt != attempt || press.Placement != peer.Placement || press.Unit != peer.Pose.Unit)
            return;
        peer.Buttons[static_cast<unsigned>(press.Key)] = { now, serial, press };
    }

    bool Session::TakeAction(std::uint8_t slot, Action action, Controls* sampled) noexcept
    {
        if (slot >= Capacity || action >= Action::Count)
            return false;
        auto& peer = peers[slot];
        auto& edge = peer.Buttons[static_cast<unsigned>(action)];
        const auto& press = edge.Input;
        if (press.Key != action)
            return false;
        const auto* pad = GetControls(slot);
        if (!pad || (pad->Buttons & Controls::Menu) || !peer.Pose.Playing || !peers[0].Pose.Playing ||
            now - edge.Received > InputLifetime || press.Attempt != attempt || press.Placement != peer.Placement || press.Unit != peer.Pose.Unit)
        {
            edge = {};
            return false;
        }
        // The corresponding weapon selection datagram can arrive after TCP.
        if (press.Weapon && (press.Weapon != pad->Weapon || press.Weapon != peer.Pose.Weapon))
            return false;
        if (sampled)
        {
            // Recoil belongs to the next look update. Compare serials from the
            // same connection so a newer datagram cannot tilt a queued shot.
            const LookSample* prior = nullptr;
            for (unsigned n = 0; n < peer.Count; ++n)
            {
                const auto& candidate = peer.Look[(peer.Cursor + peer.Look.size() - 1 - n) % peer.Look.size()];
                if (IsNewer(edge.Serial, candidate.Serial))
                {
                    prior = &candidate;
                    break;
                }
            }
            if (!prior || now - prior->Received > InputLifetime || (press.Weapon && prior->Pad.Weapon != press.Weapon))
                return false;
            *sampled = prior->Pad;
        }
        edge = {};
        return true;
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
        // Ordered streams belong to this connection. A guest can consume
        // world changes while a scripted camera still owns its character.
        channel.AcknowledgeRecords({ .Shots = input.Shots, .World = input.World });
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
        channel.BaselineReceipt = { input.Token, input.Next };
        if (input.Unit != host.Unit || input.Phase != Readiness::Active)
            return;
        peer.Sampled = now;
        peer.Command = input;
        if ((input.Pad.Buttons & Controls::Menu) || !peer.Placement || pose.Down)
        {
            peer.Buttons = {};
            peer.Count = peer.Cursor = 0;
        }
        else
        {
            peer.Look[peer.Cursor] = { now, serial, input.Pad };
            peer.Cursor = static_cast<std::uint8_t>((peer.Cursor + 1) % peer.Look.size());
            if (peer.Count < peer.Look.size())
                ++peer.Count;
        }
        if (!peer.Placement && channel.Mission.Confirmed(channel.BaselineReceipt))
            peer.ReadyToSpawn = true;
    }

    void Session::SendFeedback(std::uint8_t slot)
    {
        const auto& peer = peers[slot];
        const auto& host = peers[0].Pose;
        const auto& pose = peer.Pose;
        // A fresh deployment needs its own health budget before it can be acknowledged.
        if (peer.Placement && !pose.Down && !peer.Health)
            return;
        std::uint8_t flags = 0;
        if (!pose.Down && peer.Checkpoint)
            flags |= Feedback::Checkpoint;
        if (pose.Waiting && pose.Waiting == host.Unit + 1)
            flags |= Feedback::AtGate;
        Write(outgoing, 0, Feedback{ attempt, peer.Placement, peer.Serial, pose.Feet, pose.Yaw, host.Load, pose.Load, host.Unit, flags, peer.Health });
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
        const auto placed = prediction.GetPlacement();
        if (local.Ready && !local.Joining && local.Level == host.Level && local.Unit == update.Unit && local.Load == update.Guest &&
            (!placed || placed == update.Placement || (update.Placement && IsNewer(update.Placement, placed))))
            feedback = update;
    }

    const Feedback* Session::GetFeedback() const noexcept
    {
        return feedback && feedback->Placement ? &*feedback : nullptr;
    }

    std::optional<Correction> Session::TakeCorrection() noexcept
    {
        const auto current = std::exchange(feedback, std::nullopt);
        if (!current)
            return {};
        // A player can be killed before seeing the first reply for a new
        // placement. Acknowledge it even though a fallen body cannot move.
        if (current->Down() && prediction.GetPlacement() != current->Placement)
            prediction.Applied({ current->Feet, current->Yaw, current->Placement });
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
