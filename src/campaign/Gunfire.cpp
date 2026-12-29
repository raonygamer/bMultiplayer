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
            // A failed launcher lookup must never borrow an unrelated report.
            if (entry.Name == *ResourceKey::Encode("BG1_GRL") || entry.Name == *ResourceKey::Encode("BG1_RPG"))
                return;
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

        /// @param actor Current partner, if its model has arrived.
        /// @param entry Local settings for the transmitted shot.
        /// @param suppressed Whether the shot used a suppressor.
        /// @param frame Receives the world transform at the visible barrel.
        /// @return Whether the character can own the effect for its full lifetime.
        bool Locate(Character* actor, const WeaponDefinition& entry, bool suppressed, MuzzleTransform& frame)
        {
            if (!actor || !actor->Attachments || !actor->Attachments->Weapon || !actor->Rig || !actor->Rig->Bones ||
                actor->Rig->Bones->Weapon < 0 || !actor->Rig->Weapon || !actor->Carried.Weapon || actor->Carried.Weapon->Definition.Get() != &entry)
                return false;

            // BLACK uses the weapon socket plus the held gun's local offset
            // (0x176C67 through 0x176DAE). Retain the same origin for streaks.
            const auto& socket = actor->Rig->Weapon->World;
            const auto& barrel = entry.Optics->Barrel;
            const float extension = suppressed && entry.Flash ? entry.Flash->SuppressorOffset : 0.f;
            auto position = socket.Position;
            float distance = 0.f;
            for (unsigned i = 0; i < 3; ++i)
            {
                position[i] += socket.Right[i] * barrel[0] + socket.Up[i] * barrel[1] + socket.Forward[i] * (barrel[2] + extension);
                const float offset = position[i] - actor->Position[i];
                distance += offset * offset;
            }
            // A newly streamed rig can exist a frame before its first pose.
            if (!(distance > .01f && distance < 16.f))
                return false;
            frame = socket;
            position[3] = 1.f;
            frame.Position = position;
            return true;
        }

        /// @param source Aligned source retained for the particle queue.
        /// @param direction Validated outgoing ray.
        /// @param key Level particle resource.
        /// @param actor Validated owner of an animated flash, or null for a fixed fallback.
        void Flash(EffectSource& source, const Vector4& direction, std::uint64_t key, Character* actor)
        {
            if (!key || !FireEffects::Emit || !SceneEffects::Current || !*SceneEffects::Current)
                return;
            const auto queue = GPointer<FireEffects>::Of(&(*SceneEffects::Current)->Fire);
            if (actor)
            {
                // The native actor path detaches effects on release (0x1CA8A7).
                FireEffects::Emit(queue, key, GPointer<Character>::Of(actor).As<const EffectSource>(), 1, FireEffects::Weapon);
                return;
            }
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
            FireEffects::Emit(queue, key, GPointer<const EffectSource>::Of(&source), 1, FireEffects::World);
        }
    }

    void Combat::Announce(std::uint8_t slot, const Shot& shot, const WeaponDefinition& entry, Replay& block)
    {
        const bool suppressed = (shot.Flags & 1) != 0;
        constexpr auto Quiet = *ResourceKey::Encode("MZ_TSUP_V01");
        const auto effect = entry.Flash ? entry.Flash->ThirdPerson : 0;
        auto* partner = actors.Partner(slot);
        block.Muzzle.Frame.Position = block.Origin;
        const bool attached = Locate(partner, entry, suppressed, block.Muzzle.Frame);
        if (attached)
            partner->Carried.Weapon->Suppressed = suppressed;
        Flash(block.Muzzle, shot.Pellets.front().Direction, suppressed ? Quiet : effect, attached ? partner : nullptr);

        if (partner)
            Report(*partner, shot.Type, entry, suppressed, GPointer<const Vector4>::Of(&block.Muzzle.Frame.Position));
    }

    void Combat::ReportLaunch(std::uint8_t slot, Launch::Kind kind, GPointer<const Vector4> position)
    {
        auto* partner = actors.Partner(slot);
        const auto* database = WeaponDatabase::Get();
        if (!partner || !database || !database->Table || kind == Launch::Kind::Hand)
            return;

        // A reliable launch can arrive after the shooter changed weapons.
        // The launch type still identifies the sound, including the M16A2's grenade.
        const auto name = kind == Launch::Kind::Rocket ? *ResourceKey::Encode("BG1_RPG") : *ResourceKey::Encode("BG1_GRL");
        for (unsigned id = 0; id < database->Table->Count; ++id)
        {
            const auto* entry = database->Definition(id);
            if (entry && entry->Name == name && entry->Optics)
            {
                Report(*partner, id, *entry, false, position);
                return;
            }
        }
    }

    void Combat::Report(Character& partner, std::uint32_t id, const WeaponDefinition& entry, bool suppressed, GPointer<const Vector4> position)
    {
        const auto slot = PartnerSlot(partner.Object.Key);
        if (slot >= Capacity || !partner.Brain)
            return;
        const auto weapon = partner.Carried.Weapon;
        const auto sound = weapon && weapon->Primary ? weapon->Primary->Sound : nullptr;
        if (sound && sound->Claimed && WeaponSound::Fire)
        {
            auto& bound = shooters[slot].Voice;
            if (!sound->Definition || bound.Name != entry.Name || bound.Sound != sound || bound.Definition != sound->Definition.GetAddress())
            {
                Bind(sound, entry, partner.Brain->Type);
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
        const auto noise = (*WeaponDatabase::NoiseClasses)[id];
        // Hearing reads suppression back from the shooter during this call.
        const auto saved = weapon ? weapon->Suppressed : 0;
        if (weapon)
            weapon->Suppressed = suppressed;
        AIManager::ReportShot(noise, GPointer<AIManager>::Of(ai), position, GPointer<Character>::Of(&partner));
        if (weapon)
            weapon->Suppressed = saved;
    }

    void Combat::Trace(Replay& block, float reach)
    {
        if (!(reach > 0 && reach <= 4000) || !Tracers::Add || !SceneEffects::Current || !*SceneEffects::Current)
            return;
        const auto& start = block.Muzzle.Frame.Position;
        float forward = 0;
        for (unsigned axis = 0; axis < 3; ++axis)
        {
            block.End[axis] = block.Origin[axis] + block.Direction[axis] * reach;
            forward += (block.End[axis] - start[axis]) * block.Direction[axis];
        }
        if (!(forward > 0))
            return;
        block.End[3] = 1;
        Tracers::Add(GPointer<Tracers>::Of(&(*SceneEffects::Current)->Streaks), 1, GPointer<const Vector4>::Of(&start), GPointer<const Vector4>::Of(&block.End));
    }
}
