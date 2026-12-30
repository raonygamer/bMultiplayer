#include <multiplayer/campaign/WeaponParts.hpp>

#include <multiplayer/campaign/WeaponClips.hpp>
#include <multiplayer/campaign/WeaponHold.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/black/ResourceKey.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <span>

namespace multiplayer::campaign
{
    using foundry::GPointer;

    namespace
    {
        /// Inclusive vertex range of one disconnected part of a BLACK pickup.
        struct Range
        {
            unsigned First; ///< Start of this UV island.
            unsigned Last;  ///< Final vertex in the island.
        };

        /// Strip signature and magazine islands for one detail level in guns.bin.
        struct Section
        {
            std::uint32_t Signature;             ///< FNV-1a over the source strip's 16-bit indices.
            std::array<Range, 5> Islands;        ///< Disjoint vertices belonging to the magazine.
            std::array<std::uint16_t, 8> Grip{}; ///< Top and bottom corners where the closed grip has no separate magazine.

            /// @param vertex Index into the original vertex buffer.
            /// @return Whether this vertex moves with the magazine.
            bool Contains(unsigned vertex) const noexcept
            {
                for (const auto [first, last] : Islands)
                    if (last && vertex >= first && vertex <= last)
                        return true;
                return false;
            }
        };

        /// Map between a first-person magazine locator and a rigid world mesh.
        struct Mapping
        {
            std::uint64_t Key;             ///< Name in the weapon database.
            unsigned Count;                ///< First-person palette size.
            unsigned Bone;                 ///< Magazine joint in this palette.
            Vector Seat;                   ///< Latched origin relative to the trigger in barrel axes (metres).
            std::array<Section, 3> Detail; ///< Far to near topology.
        };

        // Both model tables can change with a replacement mesh. Match the
        // hierarchy and every detail strip before separating any triangles.
        using black::ResourceKey;
        /// Joint numbers, closed magazine seats and matching mesh sections.
        constexpr Mapping Weapons[] = {
            { *ResourceKey::Encode("BG1_AK1"), 42, 31, { .0191f, .0053f, .2425f }, { { { 0x29938759, { { { 0, 1 }, { 48, 49 }, { 60, 63 }, { 66, 69 } } } }, { 0x2DDF4B71, { { { 64, 91 }, { 96, 103 } } } } } } },
            { *ResourceKey::Encode("BG1_ASR"), 43, 32, { .0193f, .0104f, .1968f }, { { { 0x81D2C318, { { { 62, 69 } } } }, { 0x67159B49, { { { 326, 345 } } } }, { 0xD59DE2FA, { { { 229, 234 }, { 308, 311 }, { 315, 316 }, { 320, 321 }, { 343, 356 } } } } } } },
            { *ResourceKey::Encode("BG1_M16"), 41, 27, { .0193f, .0104f, .1968f }, { { { 0x33EBFA65, { { { 429, 448 } } } } } } },
            { *ResourceKey::Encode("BG1_BNS"), 43, 28, { .0193f, .0104f, .1968f }, { { { 0xBCE9E74E, { { { 387, 406 } } } } } } },
            { *ResourceKey::Encode("BG1_MP1"), 44, 32, { .0193f, -.0079f, .2022f }, { { { 0x24C13E62, { { { 20, 27 } } } }, { 0xAB2D6F44, { { { 293, 328 } } } } } } },
            { *ResourceKey::Encode("BG1_SM3"), 43, 31, { .0253f, -.0377f, .0792f }, { { { 0x0820095B, { { { 460, 501 } } } } } } },
            { *ResourceKey::Encode("BG1_SMG"), 43, 32, { .0253f, -.0377f, .0792f }, { { { 0x12EE02B6, { { { 24, 34 } } } }, { 0x71517130, { { { 162, 181 } } } } } } },
            { *ResourceKey::Encode("BG1_SNR"), 44, 32, { .0266f, .0369f, .2086f }, { { { 0xD4219BF4, { { { 85, 99 } } } }, { 0x4D54C13E, { { { 259, 278 } } } } } } },
            // On pistols the loaded magazine is completely enclosed. Reuse
            // the dark inside faces of the grip for the detachable insert.
            { *ResourceKey::Encode("BG1_GK1"), 44, 32, { .0261f, .0244f, .0581f }, { { { 0xAB457B62, {}, { 10, 12, 22, 20, 14, 16, 19, 18 } }, { 0xB4DB68F8, {}, { 20, 22, 72, 70, 28, 31, 40, 38 } } } } },
            { *ResourceKey::Encode("BG1_PST"), 44, 32, { .0261f, .0244f, .0581f }, { { { 0x86C6359E, {}, { 20, 30, 34, 26, 24, 32, 28, 22 } }, { 0xC6483637, {}, { 155, 185, 193, 165, 159, 187, 190, 162 } } } } },
            // The distant P90 merges its magazine into the receiver.
            { *ResourceKey::Encode("BG1_P90"), 42, 31, { .0193f, .1140f, .2111f }, { { { 0x831DD015, {} }, { 0x4B810BA3, { { { 345, 368 } } } } } } },
        };

        /// @param key Name of an equipped weapon.
        /// @return Skeleton and mesh mapping if the model has a detachable part.
        const Mapping* Find(std::uint64_t key) noexcept
        {
            const auto found = std::ranges::find(Weapons, key, &Mapping::Key);
            return found == std::end(Weapons) ? nullptr : found;
        }

        /// @param v A row of a native transform.
        /// @return The three spatial components.
        Vector XYZ(const black::Vector4& v) noexcept
        {
            return { v[0], v[1], v[2] };
        }
    }

    /// Only the index runs and mesh headers differ. All materials, vertex
    /// buffers, selection masks and level-of-detail thresholds are borrowed.
    struct WeaponParts::Geometry
    {
        /// A draw using a subset of the stage model's indices.
        struct Part
        {
            black::PickupModel Model;                 ///< Copy of the dictionary entry.
            std::array<black::PickupMesh, 3> Meshes;  ///< Per-detail vertex streams.
            std::array<black::PickupStrip, 3> Strips; ///< Per-detail index ranges.

            /// @param model Original stage entry.
            void Bind(const black::PickupModel& model) noexcept
            {
                Model = model;
                Model.Meshes = GPointer<black::PickupMesh>::Of(Meshes.data());
                for (unsigned i = 0; i < model.Count; ++i)
                {
                    Meshes[i] = model.Meshes[i];
                    Strips[i] = *Meshes[i].Draws;
                    Meshes[i].Draws = GPointer<black::PickupStrip>::Of(&Strips[i]);
                }
            }
        };

        bool Enclosed;                              ///< The native receiver already includes the entire grip.
        Part Gun;                                   ///< Fixed receiver, stock and barrel.
        Part Magazine;                              ///< Removable part of the original model.
        std::array<std::uint16_t, 3 * 768> Indices; ///< All detail levels together. The largest has 754 triangles.

        /// @param source Stage entry resolved by the title.
        /// @param map First-person joint and corresponding model sections.
        /// @return False for incomplete, unknown or inseparable geometry.
        bool Split(const black::PickupModel& source, const Mapping& map) noexcept
        {
            if (!source.Meshes || !source.Count || source.Count > map.Detail.size() || !source.Materials)
                return false;
            std::size_t end = 0;
            auto sections = map.Detail;
            for (unsigned i = 0; i < source.Count; ++i)
            {
                const auto& mesh = source.Meshes[i];
                if (!mesh.Draws || mesh.Count != 1 || mesh.Stride != sizeof(black::PickupVertex))
                    return false;
                const auto& strip = *mesh.Draws;
                if (!strip.Indices || strip.Primitive != 6 || strip.Count < 3 || strip.Count > 1036)
                    return false;
                std::uint32_t hash = 2166136261;
                for (std::uint32_t j = 0; j < strip.Count; ++j)
                    hash = (hash ^ strip.Indices[j]) * 16777619;
                // guns_s.bin adds vertices to only these two close models.
                // The G36C keeps its magazine indices. The Uzi moves them.
                if (sections[i].Signature == 0x71517130 && hash == 0x328F77CF)
                    sections[i] = { hash, { { { 158, 177 } } } };
                else if (sections[i].Signature == 0xD59DE2FA && hash == 0xC0215413)
                    sections[i].Signature = hash;
                if (sections[i].Signature != hash)
                    return false;
            }
            Enclosed = map.Detail.front().Grip.front() != 0;
            Gun.Bind(source);
            Magazine.Bind(source);
            for (unsigned i = 0; i < source.Count; ++i)
            {
                const auto& draw = *source.Meshes[i].Draws;
                const auto& section = sections[i];
                if (Enclosed)
                {
                    constexpr std::uint8_t Faces[] = { 0, 1, 2, 0, 2, 3, 4, 7, 6, 4, 6, 5, 0, 4, 5, 0, 5, 1, 3, 2, 6, 3, 6, 7, 0, 3, 7, 0, 7, 4, 1, 5, 6, 1, 6, 2 };
                    auto& strip = Magazine.Strips[i];
                    strip.Indices = GPointer<std::uint16_t>::Of(Indices.data() + end);
                    strip.Count = std::size(Faces);
                    strip.Primitive = 5;
                    for (auto vertex : Faces)
                        Indices[end++] = section.Grip[vertex];
                    continue;
                }
                const auto indices = draw.Indices.Get();
                for (auto* part : { &Gun, &Magazine })
                {
                    auto& strip = part->Strips[i];
                    const auto first = end;
                    for (std::uint32_t j = 2; j < draw.Count; ++j)
                    {
                        const auto a = indices[j - 2], b = indices[j - 1], c = indices[j];
                        if (a == b || a == c || b == c)
                            continue;
                        const bool detachable = section.Contains(a);
                        if (detachable != (part == &Magazine))
                            continue;
                        if (end + 3 > Indices.size() || section.Contains(b) != detachable || section.Contains(c) != detachable)
                            return false;
                        Indices[end++] = (j & 1) ? b : a;
                        Indices[end++] = (j & 1) ? a : b;
                        Indices[end++] = c;
                    }
                    strip.Primitive = 5; // Independent triangles, retaining the strip's winding.
                    strip.Count = static_cast<std::uint32_t>(end - first);
                    strip.Indices = GPointer<std::uint16_t>::Of(Indices.data() + first);
                    if (!strip.Count)
                    {
                        if (part != &Magazine || i + 1 == source.Count)
                            return false;
                        part->Meshes[i].Count = 0;
                    }
                }
            }
            return true;
        }
    };

    unsigned WeaponParts::Bone(std::uint64_t key) noexcept
    {
        const auto* mapping = Find(key);
        return mapping ? mapping->Bone : 0;
    }

    Joint WeaponParts::Sample(std::uint64_t key, const black::WeaponRig& rig, Vector wrist, const black::MuzzleTransform& support) noexcept
    {
        const auto* map = Find(key);
        if (!map || !rig.Palette || !rig.Muzzle || !rig.Palette->Current || rig.Palette->Count != static_cast<std::int16_t>(map->Count))
            return {};
        const auto& root = rig.Muzzle->Local;
        const auto& part = rig.Palette->Current[map->Bone];
        const ClipPose frame{
            { XYZ(root.Right), XYZ(root.Up), XYZ(root.Forward), wrist },
            { XYZ(support.Right), XYZ(support.Up), XYZ(support.Forward), XYZ(support.Position) },
            { XYZ(part.Right), XYZ(part.Up), XYZ(part.Forward), XYZ(part.Position) }
        };
        return Sample(key, frame, rig.Palette->Sampled);
    }

    Joint WeaponParts::Sample(std::uint64_t key, const ClipPose& frame, float phase) noexcept
    {
        const auto* map = Find(key);
        if (!map)
            return {};
        const auto& gun = frame.Gun;
        const auto& clip = frame.Magazine;
        const auto& wrist = gun.Position;
        Vector delta{};
        for (unsigned i = 0; i < 3; ++i)
            delta[i] = clip.Position[i] - wrist[i];
        // Rotate around the animated locator, not around the weapon's
        // pivot. The joint axes match the barrel when the latch closes.
        Joint relative{ gun.Inverse(clip.Right), gun.Inverse(clip.Up), gun.Inverse(clip.Forward), gun.Inverse(delta) };
        if (map->Detail.front().Grip.front())
        {
            // The pistol clip reuses one locator. Outside the view it jumps
            // from the ejected magazine to the spare. Follow the replacement
            // in the hand until the two locators meet during insertion.
            const bool glock = key == *ResourceKey::Encode("BG1_GK1");
            if (phase < (glock ? 37.f : 13.f) || phase > (glock ? 75.f : 87.f))
                return {};
            // Both pistol magazine joints face backward at rest.
            for (unsigned i = 0; i < 3; ++i)
            {
                relative.Right[i] = -relative.Right[i];
                relative.Forward[i] = -relative.Forward[i];
            }
            if (phase < (glock ? 55.f : 26.f))
            {
                constexpr Joint Insert{ { 0, 0, -1 }, { 0, -1, 0 }, { -1, 0, 0 }, { -.071f, -.067f, .022f } };
                auto spare = frame.Support.Transform(Insert);
                for (unsigned i = 0; i < 3; ++i)
                    spare.Position[i] -= wrist[i];
                relative = { gun.Inverse(spare.Right), gun.Inverse(spare.Up), gun.Inverse(spare.Forward), gun.Inverse(spare.Position) };
            }
            // The soldier's knuckles extend beyond the first-person wrist.
            // Carry the base in the palm until the magazine enters the well.
            if (glock)
            {
                const auto weight = std::clamp((69.f - phase) / 12.f, 0.f, 1.f);
                const auto offset = gun.Inverse(frame.Support.Rotate({ -.044f, .017f, 0 }));
                for (unsigned i = 0; i < 3; ++i)
                    relative.Position[i] += weight * offset[i];
            }
        }
        const auto seat = relative.Rotate(map->Seat);
        for (unsigned i = 0; i < 3; ++i)
            relative.Position[i] -= seat[i];
        return relative;
    }

    void WeaponParts::Prepare(std::uint64_t key, GPointer<const void> model)
    {
        if (!model || original == model)
            return;
        const auto* mapping = Find(key);
        if (!mapping)
            return;
        original = nullptr;
        if (!geometry)
            geometry = foundry::GAllocator::Allocate<Geometry>();
        if (geometry && geometry->Split(*model.As<const black::PickupModel>(), *mapping))
            original = model;
    }

    void WeaponParts::Reset() noexcept
    {
        original = nullptr;
    }

    bool WeaponParts::Place(const black::CharacterAttachments& source, const Joint& motion, const WeaponModel::Selection& model, Attachment& output) const noexcept
    {
        const bool close = model.Complete && model.Source == source.Weapon;
        if (!source.Frame || source.Selected || (close ? !model.Magazine : !geometry || !original || original != source.Weapon))
            return false;
        // Keep the untouched model and one draw while the magazine is seated.
        float extent = 0;
        for (unsigned i = 0; i < 3; ++i)
            extent += motion.Position[i] * motion.Position[i];
        if (extent < .000004f && motion.Up[1] > .9999f && motion.Forward[2] > .9999f)
            return false;
        const auto& frame = source.Frame->World;
        const Joint socket{ XYZ(frame.Right), XYZ(frame.Up), XYZ(frame.Forward), XYZ(frame.Position) };
        // The world model's origin is offset from the first-person wrist.
        // Apply the motion in wrist axes, then return to the socket.
        auto delta = motion;
        const auto offset = motion.Rotate(WeaponHold::Trigger);
        for (unsigned i = 0; i < 3; ++i)
            delta.Position[i] += WeaponHold::Trigger[i] - offset[i];
        auto clip = socket.Transform(delta);
        if (!close && geometry->Enclosed)
        {
            for (unsigned i = 0; i < 3; ++i)
            {
                clip.Right[i] *= .70f;
                clip.Forward[i] *= .57f;
            }
        }
        output.Frame = *source.Frame;
        auto& world = output.Frame.World;
        std::ranges::copy(clip.Right, world.Right.begin());
        std::ranges::copy(clip.Up, world.Up.begin());
        std::ranges::copy(clip.Forward, world.Forward.begin());
        std::ranges::copy(clip.Position, world.Position.begin());
        output.Gun = source;
        output.Clip = source;
        if (close)
        {
            output.Gun.Weapon = model.Body;
            output.Clip.Weapon = model.Magazine;
        }
        else
        {
            output.Gun.Weapon = GPointer<black::PickupModel>::Of(&geometry->Gun.Model);
            output.Clip.Weapon = GPointer<black::PickupModel>::Of(&geometry->Magazine.Model);
        }
        output.Clip.Frame = GPointer<black::WeaponFrame>::Of(&output.Frame);
        return true;
    }
}
