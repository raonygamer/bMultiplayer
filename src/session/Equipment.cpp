#include <multiplayer/session/Session.hpp>

namespace multiplayer::session
{
    using namespace protocol;

    bool Session::PublishEquipment(std::uint8_t slot, Equipment record, bool checkpoint)
    {
        if (room.Mode != Role::Host || !slot || slot >= Capacity || !peers[slot].ID || !peers[0].Pose.Ready || !attempt)
            return false;
        auto& recipient = peers[slot];
        auto& previous = checkpoint ? recipient.Saved : recipient.Equipment;
        record.Host = peers[0].Pose.Load;
        record.Attempt = attempt;
        if (checkpoint)
            record.Flags = Equipment::Saved;
        else if (recipient.Pressed)
        {
            // A press can be waiting for the matching selection or weapon recovery.
            // Never acknowledge it before consumption or expiry.
            for (const auto& edge : recipient.Buttons)
                if (edge.Input.Key != Action::Count && now - edge.Received <= InputLifetime)
                    return false;
            record.Press = recipient.LastPress;
            record.Flags |= Equipment::Confirmed;
        }
        if (previous == record)
            return true;
        if (!record.Valid())
            return false;
        Write(outgoing, 0, record);
        if (!Transmit(slot, Kind::Equipment, sizeof(record)))
            return false;
        if (!checkpoint && recipient.Pose.Gauge.Packs() != record.Packs)
        {
            recipient.Pose.Gauge.SetPacks(record.Packs);
            recipient.PoseChanged = true;
        }
        previous = record;
        return true;
    }

    const Equipment* Session::EquipmentForLoad(bool checkpoint) const noexcept
    {
        if (room.Mode != Role::Guest || room.Local >= Capacity)
            return nullptr;
        const auto& host = peers[0];
        const auto& state = checkpoint ? host.Saved : host.Equipment;
        if (!host.ID || !state.Attempt || state.Host != host.Pose.Load)
            return nullptr;
        return &state;
    }

    const Equipment* Session::EquipmentForSpawn(bool checkpoint) const noexcept
    {
        // A restored live record changes throughout the attempt. The reliable
        // checkpoint can already be available before the next host sample.
        if (checkpoint)
            if (const auto* saved = EquipmentForLoad(true))
                return saved;
        const auto* live = EquipmentForLoad();
        return live && (live->Flags & Equipment::Restored) ? live : nullptr;
    }

    bool Session::CanPredictFire(unsigned weapon) const noexcept
    {
        const auto* state = EquipmentForLoad();
        return state && state->Attempt == attempt && weapon < Equipment::WeaponCount &&
               state->Selected == weapon + 1 && !(state->Flags & Equipment::Recovering);
    }

    const Equipment* Session::EquipmentForPlay() const noexcept
    {
        const auto* state = EquipmentForLoad();
        if (!state || state->Attempt != attempt || (state->Flags & Equipment::Reloading))
            return nullptr;
        const auto& host = peers[0];
        if (host.Pressed && (!(state->Flags & Equipment::Confirmed) || state->Press != host.LastPress))
            return nullptr;
        return state;
    }
}
