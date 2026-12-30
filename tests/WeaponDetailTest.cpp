#include <multiplayer/campaign/WeaponDetail.hpp>

#include <multiplayer/campaign/WeaponClips.hpp>
#include <runner/tests/Suite.hpp>

#include <foundry/black/Equipment.hpp>
#include <foundry/black/FirstPersonMesh.hpp>
#include <foundry/black/Muzzle.hpp>

#include <cmath>
#include <cstring>
#include <limits>

namespace
{
    using namespace multiplayer::campaign;
    using Bytes = std::vector<std::byte>; ///< Synthetic unrelocated .db.

    constexpr unsigned Textures = 0x80;  ///< TEXTURE dictionary.
    constexpr unsigned Diffuse = 0x1C0;  ///< The second texture is the one referenced by the material.
    constexpr unsigned Models = 0x400;   ///< MODELS dictionary.
    constexpr unsigned Model = 0x440;    ///< Mesh-relative addresses start here.
    constexpr unsigned Skeleton = 0x880; ///< RCBS dictionary.
    constexpr unsigned Rig = 0x8C0;      ///< Rig-relative addresses start here.

    /// @tparam T Serialized type.
    /// @param bytes Synthetic bundle.
    /// @param offset Start of the target record.
    /// @param value Contents.
    template <typename T>
    void Put(Bytes& bytes, std::size_t offset, const T& value)
    {
        if (offset > bytes.size() || sizeof(T) > bytes.size() - offset)
            throw runner::tests::Failure{};
        std::memcpy(bytes.data() + offset, &value, sizeof(value));
    }

    /// @return A synthetic gun with an offset root, an independently ordered magazine subtree
    ///         and an unreferenced accessory sharing its stream.
    Bytes Example()
    {
        using namespace black;
        Bytes bytes(0xC00);
        FirstPersonFile file = {};
        file.Count = 9;
        file.Animations = 0x800;
        file.Skeleton = Skeleton;
        Put(bytes, 0, file);
        FirstPersonResources resources = {};
        resources.Model = *ResourceKey::Encode("BODY");
        resources.Textures = Textures;
        resources.Models = Models;
        resources.Characters = 0x300;
        Put(bytes, 0, resources);
        Put(bytes, offsetof(FirstPersonFile, Count), file.Count);

        Put(bytes, Textures, *ResourceKey::Encode("TEXTURE"));
        Put(bytes, Textures + 8, 2u);
        Put(bytes, Textures + 12, 16u);
        Put(bytes, Textures + 16, std::uint64_t{ 1 });
        Put(bytes, Textures + 24, 0x40u);
        Put(bytes, Textures + 32, std::uint64_t{ 2 });
        Put(bytes, Textures + 40, Diffuse - Textures);
        PickupTexture texture = {};
        texture.Header = { 0x40001, 0x80, 0, 0x02210F29, 0 };
        Put(bytes, Textures + 0x40, texture);
        Put(bytes, Textures + 0x40 + offsetof(PickupTexture, Name), "ARM");
        Put(bytes, Diffuse, texture);
        Put(bytes, Diffuse + offsetof(PickupTexture, Name), "CoAt");
        Put(bytes, Diffuse + 0x80, 0x87654321u);

        Put(bytes, Models, *ResourceKey::Encode("MODELS"));
        Put(bytes, Models + 8, 1u);
        Put(bytes, Models + 12, 16u);
        Put(bytes, Models + 16, resources.Model);
        Put(bytes, Models + 24, Model - Models);
        FirstPersonMesh mesh = {};
        mesh.Meshes = 0x70;
        mesh.Parts = 0x68;
        mesh.Count = 1;
        mesh.Materials = 0x220;
        mesh.MaterialBytes = 8;
        mesh.TextureNames = 0x230;
        mesh.TextureCount = 1;
        mesh.BoneCount = 4;
        mesh.BoneNames = 0x260;
        Put(bytes, Model, mesh);
        Put(bytes, Model + mesh.Materials, 7u);
        Put(bytes, Model + mesh.Materials + 4, 1u);
        Put(bytes, Model + mesh.TextureNames, 0x240u);
        Put(bytes, Model + 0x240, "coat");
        Put(bytes, Model + mesh.BoneNames, std::array{ 0x280u, 0x290u, 0x2A0u, 0x2B0u });
        Put(bytes, Model + 0x280, "B");
        Put(bytes, Model + 0x290, "A");
        Put(bytes, Model + 0x2A0, "C");
        Put(bytes, Model + 0x2B0, "D");
        PickupMesh batch = {};
        batch.Data = 0xC0 - mesh.Meshes;
        batch.Draws = foundry::GPointer<const PickupStrip>(0x90 - mesh.Meshes);
        batch.Count = 1;
        batch.Stride = sizeof(FirstPersonVertex);
        Put(bytes, Model + mesh.Meshes, batch);
        constexpr std::array<std::uint16_t, 11> Strip = { 0, 1, 2, 3, 3, 4, 4, 5, 6, 7, 0 };
        PickupStrip draw = {};
        draw.Primitive = 6;
        draw.Count = Strip.size();
        draw.Indices = foundry::GPointer<const std::uint16_t>(0x200 - 0x90);
        Put(bytes, Model + 0x90, draw);
        Put(bytes, Model + 0x200, Strip);
        for (unsigned i = 0; i < 8; ++i)
        {
            FirstPersonVertex vertex = {};
            vertex.Position = { .25f + .01f * i, .125f, .02f * (i & 1u) };
            vertex.Normal = 1023;
            vertex.UV = { .375f, -.875f };
            vertex.Weights[0] = 255;
            vertex.Rows[0] = i < 4 ? 3 : 0;
            if (i == 0)
            {
                vertex.Weights = { 0, 254, 0, 0 };
                vertex.Rows = { 9, 3, 0, 0 };
            }
            if (i == 6 || i == 7)
                vertex.Rows[0] = i == 6 ? 6 : 9;
            Put(bytes, Model + 0xC0 + i * sizeof(vertex), vertex);
        }

        Put(bytes, Skeleton, *ResourceKey::Encode("RCBS"));
        Put(bytes, Skeleton + 8, 1u);
        Put(bytes, Skeleton + 12, 16u);
        Put(bytes, Skeleton + 24, Rig - Skeleton);
        SkeletonFile rig = {};
        rig.Version = 21;
        rig.Size = bytes.size() - Rig;
        rig.Hierarchy = 0x50;
        rig.Attachments = 0x258;
        Put(bytes, Rig, rig);
        Put(bytes, Rig + rig.Hierarchy, FirstPersonHierarchy{ { 4, 0x60 }, 0x100, 0x200 });
        Put(bytes, Rig + 0x60, std::array<SkeletonJoint, 4>{ { { -1, 0 }, { 0, 0 }, { 1, 0 }, { 2, 0 } } });
        constexpr MuzzleTransform Bind = { { 0, 0, 1, 0 }, { 0, 1, 0, 0 }, { -1, 0, 0, 0 }, { 0, 0, .2f, 1 } };
        Put(bytes, Rig + 0x100 + sizeof(Bind), Bind);
        for (unsigned i = 0; i < 4; ++i)
            Put(bytes, Rig + 0x200 + i * sizeof(SkeletonName), SkeletonName{ 'a' + i, {}, (i + 1) % 4 });
        Put(bytes, Rig + rig.Attachments, SkeletonTable{ 1, 0x260 });
        SkeletonSocket flash = {};
        flash.Key = 0x15987491;
        flash.Parent = 1;
        Put(bytes, Rig + 0x260, flash);
        return bytes;
    }

    /// Verify the transform, normal packing, signed UVs and the parity of a degenerate-joined strip.
    void Seated()
    {
        auto bytes = Example();
        ClipPose pose = {};
        pose.Gun.Position = { 1, 1, 1 };
        pose.Barrel.Position = { 1.1f, 1.2f, 1.3f };
        const auto model = WeaponDetail::Read(bytes, pose, 2);
        RUNNER_CHECK(model.Body == (std::vector<std::uint16_t>{ 0, 1, 2, 2, 1, 3 }));
        RUNNER_CHECK(model.Magazine == (std::vector<std::uint16_t>{ 4, 5, 6 }));
        RUNNER_CHECK(model.Vertices.size() == 7);
        if (!model.Vertices.empty())
        {
            const auto& vertex = model.Vertices.front();
            RUNNER_CHECK(std::abs(vertex.Position[0] - .1f) < 1e-5f);
            RUNNER_CHECK(std::abs(vertex.Position[1] - .325f) < 1e-5f);
            RUNNER_CHECK(std::abs(vertex.Position[2] - .75f) < 1e-5f);
            RUNNER_CHECK(vertex.Normal == 511u << 22);
            RUNNER_CHECK(vertex.UV[0] == .375f && vertex.UV[1] == -.875f);
        }
        RUNNER_CHECK(!model.Texture.Header.Data && model.Texture.Header.Format == 0x02210F29);
        RUNNER_CHECK(model.Pixels.size() == 16 && model.Pixels[0] == std::byte{ 0x21 });
        Put(bytes, Diffuse + offsetof(black::PickupTexture, Header) + offsetof(foundry::host::d3d::layout::Texture, Format), 0x02210E29u);
        const auto rigid = WeaponDetail::Read(bytes, pose, 0);
        RUNNER_CHECK(rigid.Magazine.empty() && rigid.Body.size() == 9);
        RUNNER_CHECK(rigid.Texture.Header.Format == 0x02210E29);
    }

    /// Reject malformed section offsets, invalid influences and incomplete texture data as a unit.
    void Rejected()
    {
        const auto original = Example();
        const auto reject = [&](std::size_t offset, auto value)
        {
            auto bytes = original;
            Put(bytes, offset, value);
            const auto model = WeaponDetail::Read(bytes, {}, 2);
            RUNNER_CHECK(model.Vertices.empty() && model.Body.empty() && model.Magazine.empty() && model.Pixels.empty());
        };
        reject(offsetof(black::FirstPersonResources, Models), 0xFFFFFFFFu);
        reject(Model + offsetof(black::FirstPersonMesh, Parts), 0xFFFFFFFFu);
        reject(Model + 0x70 + offsetof(black::PickupMesh, Stride), 24u);
        reject(Model + 0x90 + offsetof(black::PickupStrip, Count), 0xFFFFFFFFu);
        reject(Model + 0x200, std::uint16_t{ 9 });
        reject(Model + 0xC0 + offsetof(black::FirstPersonVertex, Rows) + 2, std::uint16_t{ 5 });
        reject(Model + 0xC0, std::numeric_limits<float>::quiet_NaN());
        reject(Model + 0x224, 0u);
        reject(Rig + 0x60 + sizeof(black::SkeletonJoint), 1u);
        reject(Rig + 0x50 + offsetof(black::FirstPersonHierarchy, InverseBind), 0xFFFFFFF0u);
        reject(Diffuse + offsetof(foundry::host::d3d::layout::Texture, Data), 0xFFFFFFFFu);
        RUNNER_CHECK(WeaponDetail::Read(original, {}, 64).Body.empty());
        RUNNER_CHECK(WeaponDetail::Read(std::span(original).first(Rig + 8), {}, 0).Body.empty());
    }
}

/// @return Zero after checking the synthetic first-person model and malformed variants.
static int Run()
{
    Seated();
    Rejected();
    return 0;
}

/// Native suite exposed by brunner-tests.
static const runner::tests::Suite Test(BRUNNER_TEST_NAME, Run);
