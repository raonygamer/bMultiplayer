#include <multiplayer/campaign/Actors.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/black/Weapon.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    std::uint32_t Actors::PartnerAction(const black::WeaponRig& rig, const black::AnimationRequest& request) noexcept
    {
        for (std::uint8_t slot = 0; slot < partners.size(); ++slot)
        {
            auto& state = partners[slot];
            if (!state.Body || &state.Body->FireRequest != &request.Kind || state.Body->Rig.Get() != &rig || !state.Model ||
                state.Body->Object.Key != PartnerKey(slot) || state.Body->LifeState != black::Character::Alive)
                continue;
            const auto* player = network.GetPlayer(slot);
            if (!player || player->Down || player->Weapon != state.Weapon || !player->Playing)
            {
                state.Action = 0;
                return 0;
            }
            // The first-person request spans the whole action. Repeating it
            // restarts a shorter third-person clip before the action ends.
            if (network.GetSampleAge(slot) > InputLifetime)
                return 0;
            const auto action = player->Stance & Player::Action;
            if (action == state.Action)
                return 0;
            state.Action = static_cast<std::uint8_t>(action);
            ArmPose hands;
            if ((action == Player::Firing || action == Player::Reloading) && state.Arms.Read(lastUpdate, hands))
                return 0;
            switch (action)
            {
            case Player::Firing:
                return black::AnimationRequest::Fire;
            case Player::Reloading:
                return black::AnimationRequest::Reload;
            case Player::Throwing:
                return black::AnimationRequest::Throw;
            case Player::Striking:
                return black::AnimationRequest::Strike;
            }
            return 0;
        }
        return 0;
    }

    void Actors::Record(const black::WeaponRig& rig, const black::AnimationRequest& request)
    {
        const auto* manager = black::AIManager::Get();
        if (!manager || request.Clip < 0x29 || request.Clip > 0x2B || request.Part >= 16)
            return;
        for (const auto& brain : manager->Brains)
        {
            if (!brain.IsRunning() || brain.Index >= wounds.size() || brain.Body->Rig.Get() != &rig)
                continue;
            const auto key = brain.Body->Object.Key;
            if (IsPartner(key))
                return;
            auto& hit = Observe(brain.Index, key);
            ++hit.Sequence;
            hit.Clip = static_cast<std::uint8_t>(request.Clip);
            hit.Part = static_cast<std::uint8_t>(request.Part);
            hit.Flags = (hit.Flags & ~1u) | (request.Back != 0);
            return;
        }
    }

    void Actors::Act(black::AIBrain& brain, Control& control, const Pose& pose)
    {
        auto& body = *brain.Body;
        const bool swing = (pose.Actions & 1) != 0;
        if (swing && !control.Swinging)
            control.Pending = true;
        control.Swinging = swing;
        if (auto weapon = body.Carried.Weapon)
        {
            std::copy(pose.Aim.begin(), pose.Aim.end(), weapon->Aim.begin());
            if (const auto primary = weapon->Primary)
            {
                brain.Fire = control.Shots.Drive(pose.Actions, pose.Fire != 0, primary->Rounds);
                if (weapon->State == 4)
                    control.Reloaded = control.Reloading;
                else if (static_cast<std::int16_t>(primary->Rounds) <= 0 || (control.Reloading && !control.Reloaded))
                    brain.Reload = 1;
            }
            if (weapon->State >= 0x1B && weapon->State <= 0x1D)
                control.Pending = false;
            brain.Melee = control.Pending;
        }

        // A late join starts at the current sequence without replaying old hits.
        const auto& hit = pose.Hit;
        const bool play = control.Known && hit.Sequence != control.Played;
        control.Known = true;
        control.Played = hit.Sequence;
        if (!play || !body.Rig || hit.Clip < 0x29 || hit.Clip > 0x2B || hit.Part >= 16)
            return;
        if (!reaction)
        {
            auto raw = foundry::GAllocator::Allocate(sizeof(black::AnimationRequest) + 15);
            if (!raw)
                return;
            reaction = foundry::GPointer<black::AnimationRequest>((raw.GetAddress() + 15) & ~15u);
        }
        *reaction = {};
        reaction->Kind = black::AnimationRequest::Hit;
        reaction->Clip = hit.Clip;
        reaction->Part = hit.Part;
        reaction->Back = hit.Flags & 1;
        body.Hit = 1;
        black::WeaponRig::Request(body.Rig, reaction);
    }
}
