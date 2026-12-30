#include <multiplayer/campaign/WeaponDetail.hpp>

#include <multiplayer/campaign/WeaponClips.hpp>

#include <foundry/black/Equipment.hpp>
#include <foundry/black/FirstPersonMesh.hpp>
#include <foundry/black/Muzzle.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <string_view>
#include <type_traits>

namespace multiplayer::campaign
{
    namespace
    {
        using Bytes = std::span<const std::byte>; ///< Borrowed bytes from one dictionary or object.
        constexpr unsigned JointLimit = 64;       ///< Bound both the mesh palette and the animation rig independently.

        /// Reads one potentially unaligned record without dereferencing serialized guest pointers.
        /// @tparam T Type of the record.
        /// @param bytes Section owning the offset.
        /// @param offset Start of the record.
        /// @param value Receives the record if it fits.
        /// @return Whether the section contains the complete record.
        template <typename T>
        bool ReadAt(Bytes bytes, std::size_t offset, T& value) noexcept
        {
            static_assert(std::is_trivially_copyable_v<T>);
            if (offset > bytes.size() || sizeof(T) > bytes.size() - offset)
                return false;
            std::memcpy(&value, bytes.data() + offset, sizeof(T));
            return true;
        }

        /// @param bytes Section holding the string.
        /// @param offset Start of a mesh name.
        /// @return A bounded name or empty for a missing terminator.
        std::string_view Name(Bytes bytes, std::size_t offset) noexcept
        {
            if (offset >= bytes.size())
                return {};
            const auto* begin = reinterpret_cast<const char*>(bytes.data() + offset);
            const auto* end = static_cast<const char*>(std::memchr(begin, 0, std::min<std::size_t>(32, bytes.size() - offset)));
            return end ? std::string_view(begin, end) : std::string_view{};
        }

        /// @param bytes Unrelocated dictionary.
        /// @param kind Dictionary type.
        /// @param key Requested object key. Zero selects the sole rig in RCBS.
        /// @return Object bytes, empty for an unsupported dictionary or unknown object.
        Bytes Object(Bytes bytes, std::uint64_t kind, std::uint64_t key) noexcept
        {
            std::uint64_t tag;
            black::ModelDictionary dictionary;
            if (!ReadAt(bytes, 0, tag) || tag != kind || !ReadAt(bytes, 0, dictionary) || dictionary.Count > 16 || (!key && dictionary.Count != 1))
                return {};
            const std::size_t start = dictionary.Entries.GetAddress();
            std::size_t offset = 0, end = bytes.size();
            for (unsigned i = 0; i < dictionary.Count; ++i)
            {
                black::ModelEntry entry;
                if (!ReadAt(bytes, start + i * sizeof(entry), entry))
                    return {};
                const std::size_t position = entry.Object.GetAddress();
                if (position < start + dictionary.Count * sizeof(entry) || position >= bytes.size())
                    return {};
                if (!key || entry.ID() == key)
                    offset = position;
                else if (offset && position > offset)
                    end = std::min(end, position);
            }
            return offset && end > offset ? bytes.subspan(offset, end - offset) : Bytes{};
        }

        /// @param bytes TEXTURE dictionary.
        /// @param key Diffuse name referenced by the chosen mesh.
        /// @param detail Destination for the unbound texture and compressed pixels.
        /// @return Whether exactly the referenced surface could be loaded.
        /// @note USA FP textures use ordinal keys. BG1_BNS also carries the arm texture and references
        ///       BG1_M45 in its material. The retail diffuse maps are single-level DXT3 or DXT5.
        bool ReadTexture(Bytes bytes, std::uint64_t key, WeaponDetail& detail)
        {
            using namespace foundry::host::d3d::layout;
            std::uint64_t tag;
            black::ModelDictionary dictionary;
            if (!ReadAt(bytes, 0, tag) || tag != *black::ResourceKey::Encode("TEXTURE") ||
                !ReadAt(bytes, 0, dictionary) || dictionary.Count > 16)
                return false;
            for (unsigned i = 0; i < dictionary.Count; ++i)
            {
                black::ModelEntry entry;
                if (!ReadAt(bytes, dictionary.Entries.GetAddress() + i * sizeof(entry), entry))
                    return false;
                const std::size_t start = entry.Object.GetAddress();
                auto& texture = detail.Texture;
                if (!ReadAt(bytes, start, texture))
                    return false;
                const auto name = Name(bytes, start + offsetof(black::PickupTexture, Name));
                if (black::ResourceKey::Encode(name) != key)
                    continue;
                auto& header = texture.Header;
                const auto format = header.Format & 0xF00FFFFFu;
                if ((header.Common & Surface::TypeMask) != foundry::host::d3d::layout::Texture::TypeTexture || header.Size ||
                    (format != 0x10E29 && format != 0x10F29) || header.Data < sizeof(texture))
                    return false;
                const auto width = 1u << ((header.Format >> 20) & 15);
                const auto height = 1u << ((header.Format >> 24) & 15);
                const std::size_t base = start + header.Data;
                if (width < 4 || height < 4 || width > 2048 || height > 2048 || base > bytes.size() || width * height > bytes.size() - base)
                    return false;
                const auto pixels = bytes.subspan(base, width * height);
                detail.Pixels.assign(pixels.begin(), pixels.end());
                header.Data = 0;
                return true;
            }
            return false;
        }

        /// @param row Matrix axis or origin.
        /// @return Its spatial components, excluding the unused fourth lane.
        Vector XYZ(const black::Vector4& row) noexcept
        {
            return { row[0], row[1], row[2] };
        }

        /// @param frame Receiver in the wrist's axes.
        /// @return Whether its rotation is rigid and the origin is within reach.
        bool Rigid(const Joint& frame) noexcept
        {
            for (unsigned axis = 0; axis < 3; ++axis)
            {
                Vector unit = {};
                unit[axis] = 1.f;
                const auto projected = frame.Inverse(frame.Rotate(unit));
                if (!(std::abs(frame.Position[axis]) < 2.f))
                    return false;
                for (unsigned i = 0; i < 3; ++i)
                    if (!(std::abs(projected[i] - unit[i]) < .002f))
                        return false;
            }
            return true;
        }

        /// Ownership of an influence after resolving the model's skin palette.
        enum class Part : std::uint8_t
        {
            Unbound,  ///< Unused slot with no corresponding animation joint.
            Body,     ///< Rigid part of the receiver.
            Magazine, ///< Detachable subtree.
            Loose     ///< Accessory that the title hides outside its reload clip.
        };

        /// Maps each mesh skin slot to the corresponding animation joint and its detachable subtree.
        struct Skin
        {
            Joint Frame;                             ///< Resting model-to-trigger transform.
            std::array<Part, JointLimit> Parts = {}; ///< Ownership of each mesh skin slot.

            /// @param bytes RCBS object.
            /// @param model Skinned geometry bytes.
            /// @param mesh Model-relative palette metadata.
            /// @param key Model identifier from the package header.
            /// @param rest Pose before the action starts.
            /// @param magazine RCBS magazine joint, zero for an unsplit model.
            /// @return False for a missing muzzle root, invalid palette or non-rigid transform.
            /// @note The RCBS joint table and the mesh use distinct orders. On USA BG1_AK1, skin slot
            ///       27 is animation joint 31. The M16's cartridges are children of its magazine.
            ///       The Magnum's loader lives outside the receiver hierarchy. Idle clips park the
            ///       shotgun and under-barrel reload rounds below the weapon. GRL keeps its round seated.
            bool Bind(Bytes bytes, Bytes model, const black::FirstPersonMesh& mesh, std::uint64_t key, const ClipPose& rest, unsigned magazine) noexcept
            {
                black::SkeletonFile file;
                if (!ReadAt(bytes, 0, file) || file.Version != 21 || file.Size > bytes.size() || !mesh.BoneCount || mesh.BoneCount > JointLimit)
                    return false;
                bytes = bytes.first(file.Size);
                black::FirstPersonHierarchy rig;
                black::SkeletonTable sockets;
                if (!ReadAt(bytes, file.Hierarchy, rig) || !ReadAt(bytes, file.Attachments, sockets) || sockets.Count > 16 ||
                    rig.Joints.Count > JointLimit || magazine >= rig.Joints.Count)
                    return false;
                unsigned barrel = 0;
                for (unsigned i = 0; i < sockets.Count && !barrel; ++i)
                {
                    black::SkeletonSocket socket;
                    if (!ReadAt(bytes, sockets.Offset + i * sizeof(socket), socket))
                        return false;
                    if (socket.Key == 0x15987491) // Flash_Loc is attached directly to the receiver.
                        barrel = socket.Parent;
                }
                black::MuzzleTransform bind;
                if (!barrel || barrel >= rig.Joints.Count || !ReadAt(bytes, rig.InverseBind + barrel * sizeof(bind), bind))
                    return false;
                const auto body = rest.Barrel.Transform({ XYZ(bind.Right), XYZ(bind.Up), XYZ(bind.Forward), XYZ(bind.Position) });
                Vector offset = {};
                for (unsigned i = 0; i < 3; ++i)
                    offset[i] = body.Position[i] - rest.Gun.Position[i];
                Frame = { rest.Gun.Inverse(body.Right), rest.Gun.Inverse(body.Up), rest.Gun.Inverse(body.Forward), rest.Gun.Inverse(offset) };
                if (!Rigid(Frame))
                    return false;
                std::array<Part, JointLimit> types = {};
                std::array<black::SkeletonName, JointLimit> names;
                for (unsigned i = 0; i < rig.Joints.Count; ++i)
                {
                    black::SkeletonJoint joint;
                    if (!ReadAt(bytes, rig.Joints.Offset + i * sizeof(joint), joint) || !ReadAt(bytes, rig.Names + i * sizeof(names[0]), names[i]) ||
                        names[i].Joint >= rig.Joints.Count || (i == 0 ? joint.Parent != -1 : joint.Parent < 0 || static_cast<unsigned>(joint.Parent) >= i))
                        return false;
                    types[i] = i ? types[static_cast<unsigned>(joint.Parent)] : Part::Loose;
                    if (i == barrel)
                        types[i] = Part::Body;
                    if (magazine && i == magazine)
                        types[i] = Part::Magazine;
                }
                if (types[barrel] != Part::Body)
                    return false;
                for (unsigned i = 0; i < mesh.BoneCount; ++i)
                {
                    std::uint32_t slot;
                    if (!ReadAt(model, mesh.BoneNames + i * sizeof(slot), slot))
                        return false;
                    const auto name = Name(model, slot);
                    if (name == "GrenadeShell" || (name == "Shotgun_Shell" && key != *black::ResourceKey::Encode("BG1_GRL")))
                    {
                        Parts[i] = Part::Loose;
                        continue;
                    }
                    std::uint32_t hash = 0;
                    for (const char c : name)
                    {
                        const auto folded = c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c;
                        hash = hash * 65599u + static_cast<unsigned char>(folded);
                    }
                    for (unsigned j = 0; j < rig.Joints.Count; ++j)
                        if (names[j].Hash == hash)
                            Parts[i] = types[names[j].Joint];
                }
                return true;
            }

            /// @param vertex Indexed vertex in the selected weapon batch.
            /// @return Dominant part, or Unbound for a malformed address or invalid weights.
            /// @note Some weights round to 254 rather than 255. The Remington stores 26 receiver
            ///       vertices with zero influence on the first joint and 254 on the second.
            Part Assign(const black::FirstPersonVertex& vertex) const noexcept
            {
                unsigned total = 0, mobile = 0, loose = 0;
                for (unsigned i = 0; i < vertex.Weights.size(); ++i)
                {
                    const auto weight = vertex.Weights[i];
                    if (!weight)
                        continue;
                    const unsigned row = vertex.Rows[i];
                    if (row % 3 || row / 3 >= Parts.size() || Parts[row / 3] == Part::Unbound)
                        return Part::Unbound;
                    total += weight;
                    if (Parts[row / 3] == Part::Magazine)
                        mobile += weight;
                    if (Parts[row / 3] == Part::Loose)
                        loose += weight;
                }
                if (total < 252 || total > 255)
                    return Part::Unbound;
                if (loose * 2 > total)
                    return Part::Loose;
                return mobile * 2 > total ? Part::Magazine : Part::Body;
            }
        };

        /// @param normal Signed NV2A 11:11:10 normal.
        /// @param frame Rigid transform from bind space to the gun axes.
        /// @return Rotated normal, repacked for the native pickup vertex declaration.
        std::uint32_t RotateNormal(std::uint32_t normal, const Joint& frame) noexcept
        {
            const auto decode = [](std::uint32_t field, unsigned bits)
            {
                const int scale = 1 << (bits - 1);
                const int value = static_cast<int>(field & (2 * scale - 1));
                return static_cast<float>(value >= scale ? value - 2 * scale : value) / static_cast<float>(scale - 1);
            };
            const auto pack = [](float value, unsigned bits)
            {
                const auto scale = static_cast<float>((1 << (bits - 1)) - 1);
                return static_cast<std::uint32_t>(std::lround(std::clamp(value, -1.f, 1.f) * scale)) & ((1u << bits) - 1);
            };
            const auto rotated = frame.Rotate({ decode(normal, 11), decode(normal >> 11, 11), decode(normal >> 22, 10) });
            return pack(rotated[0], 11) | (pack(rotated[1], 11) << 11) | (pack(rotated[2], 10) << 22);
        }

        /// @param batch Bytes beginning at the chosen PickupMesh.
        /// @param skin Joint membership and receiver transform.
        /// @param detail Destination vertex buffer and triangle lists.
        /// @return Whether a complete weapon could be decoded.
        /// @note Retail guns use one triangle strip per material. Each stream can contain vertices of
        ///       both arms and gun. Only referenced vertices belong to the chosen batch.
        bool Geometry(Bytes batch, const Skin& skin, WeaponDetail& detail)
        {
            black::PickupMesh mesh;
            black::PickupStrip strip;
            if (!ReadAt(batch, 0, mesh) || mesh.Count != 1 || mesh.Stride != sizeof(black::FirstPersonVertex) || !mesh.Draws ||
                !ReadAt(batch, mesh.Draws.GetAddress(), strip) || strip.Primitive != 6 || strip.Count < 3 || strip.Count > 32768)
                return false;
            const auto indices = std::size_t(mesh.Draws.GetAddress()) + strip.Indices.GetAddress();
            if (!mesh.Data || mesh.Data >= indices || indices > batch.size() || strip.Count > (batch.size() - indices) / sizeof(std::uint16_t))
                return false;
            const std::size_t capacity = (indices - mesh.Data) / mesh.Stride;
            if (!capacity || capacity > 16384)
                return false;
            constexpr auto Unused = std::numeric_limits<std::uint16_t>::max();
            constexpr auto Hidden = Unused - 1;
            std::vector<std::uint16_t> remap(capacity, Unused);
            std::vector<std::uint8_t> moving;
            moving.reserve(capacity);
            detail.Vertices.reserve(capacity);
            detail.Body.reserve(strip.Count * 3);
            std::uint16_t a = 0, b = 0;
            for (unsigned i = 0; i < strip.Count; ++i)
            {
                std::uint16_t index;
                if (!ReadAt(batch, indices + i * sizeof(index), index) || index >= capacity)
                    return false;
                auto& c = remap[index];
                if (c == Unused)
                {
                    black::FirstPersonVertex source;
                    if (!ReadAt(batch, mesh.Data + index * sizeof(source), source) ||
                        !std::isfinite(source.UV[0]) || !std::isfinite(source.UV[1]))
                        return false;
                    const auto part = skin.Assign(source);
                    if (part == Part::Unbound)
                        return false;
                    if (part == Part::Loose)
                        c = Hidden;
                    else
                    {
                        auto position = skin.Frame.Rotate(source.Position);
                        for (unsigned j = 0; j < 3; ++j)
                        {
                            position[j] += skin.Frame.Position[j];
                            if (!(std::abs(position[j]) < 4.f))
                                return false;
                        }
                        c = static_cast<std::uint16_t>(detail.Vertices.size());
                        detail.Vertices.push_back({ position, RotateNormal(source.Normal, skin.Frame), source.UV });
                        moving.push_back(part == Part::Magazine);
                    }
                }
                if (i >= 2 && a != b && b != c && a != c && a != Hidden && b != Hidden && c != Hidden)
                {
                    auto& list = moving[a] + moving[b] + moving[c] >= 2 ? detail.Magazine : detail.Body;
                    list.push_back((i & 1) ? b : a);
                    list.push_back((i & 1) ? a : b);
                    list.push_back(c);
                }
                a = b;
                b = c;
            }
            return !detail.Body.empty();
        }

        /// @param bytes First-person model, including its material and string tables.
        /// @param mesh Model header.
        /// @param part Batch ordinal.
        /// @return Name key of the diffuse texture, zero for an invalid material.
        std::uint64_t Diffuse(Bytes bytes, const black::FirstPersonMesh& mesh, unsigned part) noexcept
        {
            black::FirstPersonPart run;
            black::PickupMaterial material;
            if (!ReadAt(bytes, mesh.Parts + part * sizeof(run), run) || run.Material < 0 ||
                static_cast<std::size_t>(run.Material) + sizeof(material) > mesh.MaterialBytes ||
                !ReadAt(bytes, mesh.Materials + static_cast<std::size_t>(run.Material), material))
                return 0;
            const auto slot = material.Diffuse.GetAddress();
            std::uint32_t name;
            if (!slot || slot > mesh.TextureCount || !ReadAt(bytes, mesh.TextureNames + (slot - 1) * sizeof(name), name))
                return 0;
            return black::ResourceKey::Encode(Name(bytes, name)).value_or(0);
        }
    }

    WeaponDetail WeaponDetail::Read(Bytes bundle, const ClipPose& rest, unsigned magazine)
    {
        using black::ResourceKey;
        black::FirstPersonFile file;
        black::FirstPersonResources resources;
        if (!ReadAt(bundle, 0, file) || !ReadAt(bundle, 0, resources) || file.Count < 7 || !resources.Model ||
            resources.Textures < sizeof(file) || resources.Textures >= resources.Characters || resources.Characters >= resources.Models ||
            resources.Models >= file.Animations || file.Animations >= file.Skeleton || file.Skeleton >= bundle.size())
            return {};
        const auto texture = bundle.subspan(resources.Textures, resources.Characters - resources.Textures);
        const auto models = bundle.subspan(resources.Models, file.Animations - resources.Models);
        const auto model = Object(models, *ResourceKey::Encode("MODELS"), resources.Model);
        const auto skeleton = Object(bundle.subspan(file.Skeleton), *ResourceKey::Encode("RCBS"), 0);
        black::FirstPersonMesh mesh;
        Skin skin;
        if (!ReadAt(model, 0, mesh) || !mesh.Count || mesh.Count > 16 || mesh.TextureCount > 16 || !skin.Bind(skeleton, model, mesh, resources.Model, rest, magazine))
            return {};
        WeaponDetail result;
        for (unsigned i = 0; i < mesh.Count; ++i)
        {
            const auto key = Diffuse(model, mesh, i);
            if (key == *ResourceKey::Encode("BG1_ARM") || key == *ResourceKey::Encode("BG1_ARM_NEW"))
                continue;
            const auto start = mesh.Meshes + i * sizeof(black::PickupMesh);
            if (!key || start >= model.size() || !result.Body.empty() || !Geometry(model.subspan(start), skin, result) ||
                !ReadTexture(texture, key, result))
                return {};
        }
        if (magazine && result.Magazine.empty())
            return {};
        return result;
    }
}
