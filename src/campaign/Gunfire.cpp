#include <multiplayer/campaign/Combat.hpp>

#include <foundry/black/ResourceKey.hpp>
#include <foundry/black/Sound.hpp>

#include <cmath>

namespace multiplayer::campaign
{
    using namespace black;

    namespace
    {
        /// Select sounds from the active level. Some missions carry only a subset of the AI voices.
        /// @param sound Slot already owned by the partner's primary weapon.
        /// @param entry Requested weapon.
        /// @param character Native character type.
        void Bind(GPointer<WeaponSound> sound, const WeaponDefinition& entry, unsigned character)
        {
            if (!WeaponSound::Bind)
                return;
            WeaponSound::Bind(0, sound, entry.Name, character);
            const auto* database = WeaponDatabase::Get();
            if (sound->Definition || !database || !database->Table)
                return;
            for (bool sameAmmo : { true, false })
            {
                for (unsigned index = 0; index < database->Table->Count; ++index)
                {
                    const auto* other = database->Definition(index);
                    if (!other || other->Name == entry.Name || !other->Optics || (other->Optics->AmmoKind == entry.Optics->AmmoKind) != sameAmmo)
                        continue;
                    WeaponSound::Bind(0, sound, other->Name, character);
                    if (sound->Definition)
                        return;
                }
            }
        }

        /// @param source Aligned source retained for the particle queue.
        /// @param direction Validated outgoing ray.
        /// @param key Level particle resource.
        void Flash(EffectSource& source, const Vector4& direction, std::uint64_t key)
        {
            if (!key || !FireEffects::Emit || !SceneEffects::Current || !*SceneEffects::Current)
                return;
            const float x = direction[0], y = direction[1], z = direction[2];
            const float horizontal = std::sqrt(x * x + z * z);
            const float length = std::sqrt(horizontal * horizontal + y * y);
            auto& frame = source.Frame;
            frame.Forward = { x / length, y / length, z / length, 0 };
            if (horizontal > .001f)
                frame.Right = { z / horizontal, 0, -x / horizontal, 0 };
            else
                frame.Right = { 1, 0, 0, 0 };
            frame.Up = { frame.Forward[1] * frame.Right[2], horizontal / length, -frame.Forward[1] * frame.Right[0], 0 };
            FireEffects::Emit(GPointer<FireEffects>::Of(&(*SceneEffects::Current)->Fire), key, GPointer<const EffectSource>::Of(&source), 1, 8);
        }
    }

    void Combat::Announce(std::uint8_t slot, const Shot& shot, const WeaponDefinition& entry, Replay& block)
    {
        const bool suppressed = (shot.Flags & 1) != 0;
        constexpr auto Quiet = *ResourceKey::Encode("MZ_TSUP_V01");
        const auto effect = entry.Flash ? entry.Flash->ThirdPerson : 0;
        block.Muzzle.Frame.Position = block.Origin;
        Flash(block.Muzzle, shot.Pellets.front().Direction, suppressed ? Quiet : effect);

        auto* partner = actors.Partner(slot);
        if (!partner)
            return;
        const auto position = GPointer<const Vector4>::Of(&block.Origin);
        const auto weapon = partner->Carried.Weapon;
        const auto sound = weapon && weapon->Primary ? weapon->Primary->Sound : nullptr;
        if (sound && sound->Claimed && WeaponSound::Fire)
        {
            auto& bound = shooters[slot].Voice;
            if (bound.Name != entry.Name || bound.Sound != sound || bound.Definition != sound->Definition.GetAddress())
            {
                Bind(sound, entry, partner->Brain->Type);
                bound = { sound, entry.Name, sound->Definition.GetAddress() };
            }
            if (sound->Definition)
                WeaponSound::Fire(sound, position, entry.Optics->Player.ShotInterval);
        }

        if (network.GetRoom().Mode != Role::Host || !AIManager::ReportShot || !WeaponDatabase::NoiseClasses || !*WeaponDatabase::NoiseClasses)
            return;
        auto* ai = AIManager::Get();
        if (!ai)
            return;
        const auto noise = (*WeaponDatabase::NoiseClasses)[shot.Type];
        // Hearing reads suppression back from the shooter during this call.
        const auto saved = weapon ? weapon->Suppressed : 0;
        if (weapon)
            weapon->Suppressed = suppressed;
        AIManager::ReportShot(noise, GPointer<AIManager>::Of(ai), position, GPointer<Character>::Of(partner));
        if (weapon)
            weapon->Suppressed = saved;
    }

    void Combat::Trace(Replay& block, float reach)
    {
        if (!(reach > 0 && reach <= 4000) || !Tracers::Add || !SceneEffects::Current || !*SceneEffects::Current)
            return;
        for (unsigned axis = 0; axis < 3; ++axis)
            block.End[axis] = block.Origin[axis] + block.Direction[axis] * reach;
        block.End[3] = 1;
        Tracers::Add(GPointer<Tracers>::Of(&(*SceneEffects::Current)->Streaks), 1, GPointer<const Vector4>::Of(&block.Origin), GPointer<const Vector4>::Of(&block.End));
    }
}
