#include <multiplayer/session/Session.hpp>

namespace multiplayer::session
{
    using namespace protocol;

    bool Session::RequestItem(ItemInput input)
    {
        if (room.Mode != Role::Guest || room.Local >= Capacity)
            return false;
        const auto& local = peers[room.Local].Pose;
        input.Attempt = attempt;
        input.Placement = prediction.GetPlacement();
        input.Unit = local.Unit;
        if (!input.Valid() || !local.Ready || local.Joining || (local.Down && input.Verb != ItemAction::Cancel))
            return false;
        Write(outgoing, 0, input);
        return Transmit(0, Kind::Item, sizeof(input));
    }

    void Session::AcceptItem(std::uint8_t slot, std::uint32_t serial, const ItemInput& input) noexcept
    {
        auto& peer = peers[slot];
        auto& queue = peer.Interactions;
        if ((queue.Received && !IsNewer(serial, queue.Serial)) || queue.Count == queue.Entries.size())
            return;
        queue.Received = true;
        queue.Serial = serial;
        if (!GetPlacement(slot) || peer.Pose.Down || peer.Pose.Joining || !peer.Pose.Ready ||
            input.Attempt != attempt || (!input.Receipt() && input.Placement != peer.Placement) || input.Unit != peer.Pose.Unit)
            return;
        queue.Entries[(queue.First + queue.Count) % queue.Entries.size()] = { input, now };
        ++queue.Count;
    }

    bool Session::TakeItem(std::uint8_t slot, ItemInput& input) noexcept
    {
        if (!GetPlacement(slot))
            return false;
        auto& peer = peers[slot];
        auto& queue = peer.Interactions;
        while (queue.Count)
        {
            const auto& entry = queue.Entries[queue.First];
            const auto& candidate = entry.Input;
            const bool valid = now - entry.Time <= 500 && candidate.Attempt == attempt && (candidate.Receipt() || candidate.Placement == peer.Placement) &&
                               candidate.Unit == peer.Pose.Unit && candidate.Unit == peers[0].Pose.Unit && !peer.Pose.Down && !peer.Pose.Joining;
            // A reliable use or drop may arrive between two control datagrams.
            // Keep its original expiry and recheck the body on every tick. A
            // receipt settles an existing grant and needs no new movement.
            if (valid && !candidate.Receipt() && !GetControls(slot))
                return false;
            queue.First = (queue.First + 1) % queue.Entries.size();
            --queue.Count;
            if (!valid)
                continue;
            input = candidate;
            return true;
        }
        return false;
    }
}
