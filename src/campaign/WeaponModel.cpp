#include <multiplayer/campaign/WeaponModel.hpp>

#include <multiplayer/campaign/WeaponHold.hpp>
#include <multiplayer/campaign/WeaponLibrary.hpp>

#include <bkrnl/Kernel.hpp>
#include <foundry/Runner.hpp>
#include <foundry/black/ResourceKey.hpp>

#include <algorithm>
#include <cstring>
#include <string_view>

namespace multiplayer::campaign
{
    using foundry::GPointer;

    namespace
    {
        constexpr std::uint32_t Physical = 0x80000000u; ///< Start of the physical address window.
        constexpr unsigned Details = 3;                 ///< Maximum number of rigid batches in a retail guns.bin entry.

        /// @param bytes End of the previous array in the contiguous allocation.
        /// @return Next aligned NV2A data offset.
        constexpr std::size_t Aligned(std::size_t bytes) noexcept
        {
            return (bytes + 127u) & ~std::size_t{ 127u };
        }

        /// @param model World model currently selected by BLACK.
        /// @return Key of its sole diffuse map, or zero if it cannot use a first-person replacement.
        std::uint64_t TextureKey(const black::PickupModel& model) noexcept
        {
            if (!model.Count || model.Count > Details || !model.Meshes || !model.Materials || model.MaterialBytes != model.Count * sizeof(black::PickupMaterial) ||
                !model.TextureNames || model.TextureCount != 1 || !model.TextureNames[0])
                return 0;
            for (unsigned i = 0; i < model.Count; ++i)
            {
                const auto& mesh = model.Meshes[i];
                if (mesh.Count != 1 || !mesh.Draws || mesh.Stride != sizeof(black::PickupVertex) || model.Materials[i].Type != 4)
                    return 0;
            }
            const std::string_view name(model.TextureNames[0].Get(), black::ResourceKey::Length);
            return black::ResourceKey::Encode(name.substr(0, name.find('\0'))).value_or(0);
        }

        /// Header layout consumed by BLACK's rigid equipment draws.
        struct Part
        {
            black::PickupModel Model;                      ///< Stage masks and detail bounds.
            std::array<black::PickupMesh, Details> Meshes; ///< Streams pointing at the shared vertex array.
            std::array<black::PickupStrip, Details> Draws; ///< Part-specific contiguous index spans.

            /// @param source Current dictionary entry for selection and culling.
            /// @param materials Material table with the matching high-detail diffuse map.
            /// @param vertices Physical offset of the immutable vertex stream.
            /// @param indices Start of this part's triangles.
            /// @param count Index count for this part.
            void Bind(const black::PickupModel& source, GPointer<black::PickupMaterial> materials, std::uint32_t vertices, GPointer<const std::uint16_t> indices, std::uint32_t count) noexcept
            {
                Model = source;
                Model.Meshes = GPointer<black::PickupMesh>::Of(Meshes.data());
                Model.Materials = materials;
                for (unsigned i = 0; i < source.Count; ++i)
                {
                    auto& mesh = Meshes[i];
                    mesh = source.Meshes[i];
                    auto& draw = Draws[i];
                    draw = *mesh.Draws;
                    draw.Primitive = 5;
                    draw.Indices = indices;
                    draw.Count = count;
                    mesh.Data = vertices;
                    mesh.Draws = GPointer<black::PickupStrip>::Of(&draw);
                }
            }
        };
    }

    /// The title queues pointers rather than taking copies. Keep the whole payload
    /// at stable addresses and borrow only the stage's selection metadata.
    struct WeaponModel::Storage
    {
        black::PickupTexture Texture;                         ///< First-person diffuse resource.
        std::array<black::PickupMaterial, Details> Materials; ///< A single-texture run at each detail.
        Part Complete;                                        ///< Both contiguous index lists in one draw.
        Part Body;                                            ///< Receiver alone while reloading.
        Part Magazine;                                        ///< Part carried by the support hand.

        /// @param detail Mounted, decoded weapon with its original material.
        /// @return One session-owned block, or null if there is insufficient physical memory.
        static GPointer<Storage> Upload(const WeaponDetail& detail)
        {
            const auto vertexBytes = detail.Vertices.size() * sizeof(black::PickupVertex);
            const auto indexBytes = (detail.Body.size() + detail.Magazine.size()) * sizeof(std::uint16_t);
            const auto image = Aligned(Aligned(sizeof(Storage)) + vertexBytes + indexBytes);
            auto* kernel = foundry::GetRunner().Kernel;
            if (!kernel || !vertexBytes || !indexBytes || detail.Pixels.empty() || detail.Pixels.size() > (4u << 20) || image > (2u << 20))
                return nullptr;
            const GPointer<std::byte> block(kernel->AllocateContiguous(static_cast<std::uint32_t>(image + detail.Pixels.size())));
            if (!block)
                return nullptr;
            const auto storage = block.As<Storage>();
            storage->Texture = detail.Texture;
            storage->Texture.Header.Data = block.GetAddress() - Physical + static_cast<std::uint32_t>(image);
            std::memcpy((block + image).Get(), detail.Pixels.data(), detail.Pixels.size());
            const auto vertices = (block + Aligned(sizeof(Storage))).As<black::PickupVertex>();
            std::ranges::copy(detail.Vertices, vertices.Get());
            // World attachments are addressed from the native socket. The
            // first-person mesh is addressed from the firing wrist instead.
            for (std::size_t n = 0; n < detail.Vertices.size(); ++n)
                for (unsigned i = 0; i < 3; ++i)
                    vertices[n].Position[i] += WeaponHold::Trigger[i];
            const auto indices = (vertices + detail.Vertices.size()).As<std::uint16_t>();
            const auto tail = std::ranges::copy(detail.Body, indices.Get()).out;
            std::ranges::copy(detail.Magazine, tail);
            return storage;
        }

        /// @param source Active stage attachment.
        /// @param detail Decoded receiver and magazine layout.
        /// @return Handles valid for every actor using this finish.
        Selection Bind(GPointer<const void> source, const WeaponDetail& detail) noexcept
        {
            const auto& model = *source.As<const black::PickupModel>();
            for (unsigned i = 0; i < model.Count; ++i)
            {
                Materials[i] = model.Materials[i];
                Materials[i].Diffuse = GPointer<const foundry::host::d3d::layout::Texture>::Of(&Texture.Header);
            }
            const auto materials = GPointer<black::PickupMaterial>::Of(Materials.data());
            const auto vertices = (GPointer<Storage>::Of(this).As<std::byte>() + Aligned(sizeof(Storage))).As<black::PickupVertex>();
            const auto indices = (vertices + detail.Vertices.size()).As<std::uint16_t>();
            const auto data = vertices.GetAddress() - Physical;
            const auto body = static_cast<std::uint32_t>(detail.Body.size());
            const auto clip = static_cast<std::uint32_t>(detail.Magazine.size());
            Complete.Bind(model, materials, data, indices, body + clip);
            Selection result{ source, GPointer<black::PickupModel>::Of(&Complete.Model), nullptr, nullptr };
            if (clip)
            {
                Body.Bind(model, materials, data, indices, body);
                Magazine.Bind(model, materials, data, indices + body, clip);
                result.Body = GPointer<black::PickupModel>::Of(&Body.Model);
                result.Magazine = GPointer<black::PickupModel>::Of(&Magazine.Model);
            }
            return result;
        }
    };

    WeaponModel::~WeaponModel()
    {
        for (const auto& finish : finishes)
            if (finish.Block)
                foundry::GetRunner().Kernel->FreeContiguous(finish.Block.GetAddress());
    }

    void WeaponModel::Reset() noexcept
    {
        active = {};
        for (auto& finish : finishes)
            if (!finish.Block)
                finish.Asset = nullptr;
    }

    WeaponModel::Selection WeaponModel::Prepare(const WeaponLibrary& library, std::uint8_t id, GPointer<const void> source)
    {
        if (!source || active.Source == source)
            return source ? active : Selection{};
        const auto* detail = library.Model(id, TextureKey(*source.As<const black::PickupModel>()));
        active = { source, nullptr, nullptr, nullptr };
        if (!detail)
            return active;
        for (auto& finish : finishes)
        {
            if (finish.Asset && finish.Asset != detail)
                continue;
            if (!finish.Asset)
            {
                finish.Asset = detail;
                finish.Block = Storage::Upload(*detail);
            }
            if (finish.Block)
                active = finish.Block->Bind(source, *detail);
            break;
        }
        return active;
    }
}
