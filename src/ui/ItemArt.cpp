#include <multiplayer/ui/ItemArt.hpp>

#include <foundry/Runtime.hpp>
#include <foundry/black/Game.hpp>
#include <foundry/black/PickupManager.hpp>
#include <foundry/black/PickupModel.hpp>
#include <foundry/black/Weapon.hpp>
#include <foundry/debug/MissionTools.hpp>
#include <foundry/interface/artwork/PromptAtlas.hpp>

#include <foundry/host/nv2a/TextureFormat.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <vector>

namespace multiplayer::ui
{
    namespace
    {
        using campaign::Inventory;
        using campaign::Item;
        using campaign::ItemKind;
        using foundry::GPointer;

        constexpr unsigned Width = 256;           ///< Natural size of the texture.
        constexpr unsigned Height = 128;          ///< Rectangular swizzle uses the low seven bits of both axes first.
        constexpr unsigned Scale = 2;             ///< Two samples along each axis.
        constexpr unsigned Pitch = Width * Scale; ///< Scratch surface row length.
        constexpr unsigned Rows = Height * Scale; ///< Scratch surface height.

        /// @param item Inventory entry.
        /// @param suppressed The rendered weapon has a fitted suppressor.
        /// @return Unique cache index independent of the level's catalog order.
        unsigned Key(const Item& item, bool suppressed)
        {
            switch (item.Kind)
            {
            case ItemKind::Weapon: {
                if (item.ID >= Inventory::WeaponCount)
                    return ~0u;
                const auto* world = black::World::Get();
                const unsigned set = (world && world->SilverWeapons ? 2u : 0u) + static_cast<unsigned>(suppressed);
                return set * Inventory::WeaponCount + item.ID;
            }
            case ItemKind::Ammo:
                return item.ID < Inventory::AmmoCount ? 4 * Inventory::WeaponCount + item.ID : ~0u;
            case ItemKind::Kit:
                return 4 * Inventory::WeaponCount + Inventory::AmmoCount;
            case ItemKind::Suppressor:
                return 4 * Inventory::WeaponCount + Inventory::AmmoCount + 1;
            }
            return ~0u;
        }

        /// @param item Equipment or supply held by the player.
        /// @param carrier Remote actor when drawing the squad HUD.
        /// @return Borrowed static model from the actor or the native catalog.
        GPointer<const black::PickupModel> Model(const Item& item, const black::Character* carrier)
        {
            if (carrier && carrier->Attachments && carrier->Carried.Weapon && carrier->Carried.Weapon->ID == item.ID)
            {
                const auto held = carrier->Attachments->GetModel();
                if (held)
                    return held.As<const black::PickupModel>();
            }
            const auto manager = black::PickupManager::Current ? *black::PickupManager::Current : nullptr;
            if (!manager || !manager->Catalog || !manager->Models)
                return nullptr;
            constexpr std::array<unsigned, 5> Table = { 2, 1, 0, 3, 4 };
            const auto table = Table[static_cast<unsigned>(item.Kind)];
            // All attachment entries use the same case. A starting suppressor
            // can lack a droppable variant, but still uses the shared artwork.
            const auto variant = item.Kind == ItemKind::Suppressor ? 0 : item.Variant(*manager);
            if (variant < 0 || variant >= manager->Catalog->Counts[table])
                return nullptr;
            unsigned index = static_cast<unsigned>(variant);
            for (unsigned i = 0; i < table; ++i)
                index += manager->Catalog->Counts[i];
            if (!carrier && item.Kind == ItemKind::Weapon && !manager->Models[index])
                foundry::GetRuntime().GetMissionTools().GetLevels().GetEquipment().Supply(*manager, index);
            return manager->Models[index].As<const black::PickupModel>();
        }

        /// Screen-space vertex after the icon's orthographic projection.
        struct Vertex
        {
            float X;                 ///< Horizontal screen coordinate.
            float Y;                 ///< Vertical screen coordinate.
            float Z;                 ///< Projected depth.
            float Light;             ///< Key and rim lighting.
            std::array<float, 2> UV; ///< Coordinates in the source diffuse map.
        };

        /// @param source Static mesh vertex.
        /// @param weapon Use a shallow angle for long guns and a three-quarter view for boxes.
        /// @return Projected position and diffuse intensity.
        Vertex Project(const black::PickupVertex& source, bool weapon)
        {
            const auto [x, y, z] = source.Position;
            const float depth = weapon ? .98f * x + .2f * z : .57f * x + .82f * z;
            const auto normal = source.Normal;
            const float nx = static_cast<float>(static_cast<std::int32_t>(normal << 21) >> 21) / 1023.f;
            const float ny = static_cast<float>(static_cast<std::int32_t>(normal << 10) >> 21) / 1023.f;
            const float nz = static_cast<float>(static_cast<std::int32_t>(normal) >> 22) / 511.f;
            const float light = std::clamp(.5f + .54f * ny + .16f * nx + .25f * nz, .13f, 1.f);
            return weapon ? Vertex{ .2f * x - .98f * z, -.99f * y + .13f * depth, .99f * depth + .13f * y, light, source.UV }
                          : Vertex{ .82f * x - .57f * z, -.91f * y + .42f * depth, .91f * depth + .42f * y, light, source.UV };
        }

        constexpr unsigned Sides = 12; ///< Radial detail of a fitted suppressor at icon scale.

        /// The suppressor pickup is a supply box. BLACK instead gives the held weapon
        /// a barrel locator and a separate offset along its forward axis (0x176C67).
        /// @param id Held weapon from the catalog.
        /// @param source Resident world mesh, in metres.
        /// @param vertices Append two rings and the end cap in the weapon's projection.
        void Attach(std::uint8_t id, std::span<const black::PickupVertex> source, std::vector<Vertex>& vertices)
        {
            const auto* database = black::WeaponDatabase::Current ? black::WeaponDatabase::Get() : nullptr;
            const auto* gun = database ? database->Definition(id) : nullptr;
            if (!gun || !gun->Optics)
                return;
            const auto& muzzle = gun->Optics->Barrel;
            const float offset = gun->Flash ? gun->Flash->SuppressorOffset : 0.f;
            const float length = offset > .04f && offset < .6f ? offset : .18f;
            // A flash locator can sit ahead of the visible barrel. Fit the rear ring
            // to the end of the mesh so the attachment stays connected.
            float end = -10.f;
            for (const auto& point : source)
                end = std::max(end, point.Position[2]);
            float x = 0, y = 0;
            unsigned count = 0;
            for (const auto& point : source)
                if (point.Position[2] >= end - .004f)
                {
                    x += point.Position[0];
                    y += point.Position[1];
                    ++count;
                }
            if (!count)
                return;
            x /= count;
            y /= count;
            if (std::abs(x - muzzle[0]) < .012f && std::abs(y - muzzle[1]) < .012f)
            {
                x = muzzle[0];
                y = muzzle[1];
            }
            const auto append = [&](float dx, float dy, float z, float light)
            {
                auto v = Project({ { x + dx, y + dy, z }, 0, {} }, true);
                v.Light = light;
                vertices.push_back(v);
            };
            for (unsigned side = 0; side < Sides; ++side)
            {
                const float angle = 2.f * std::numbers::pi_v<float> * side / Sides;
                const float dx = .023f * std::cos(angle), dy = .023f * std::sin(angle);
                const float light = .31f + .18f * std::sin(angle) + .1f * std::cos(angle);
                append(dx, dy, end - .008f, light);
                append(dx, dy, end + length, light);
            }
            append(0, 0, end + length, .06f);
        }

        /// Decoded once during icon creation. The pickup assets use DXT with specularity in alpha.
        struct Diffuse
        {
            unsigned Columns = 0;              ///< Width of the most detailed mip.
            unsigned Lines = 0;                ///< Height of the most detailed mip.
            std::vector<std::uint32_t> Pixels; ///< BGRA texels in linear order.

            /// @param model Borrowed pickup geometry and textures.
            explicit Diffuse(const black::PickupModel& model)
            {
                if (!model.Materials || model.MaterialBytes != model.Count * sizeof(black::PickupMaterial))
                    return;
                const auto texture = model.Materials[model.Count - 1].Diffuse;
                if (!texture || (texture->Common & 0x70000) != 0x40000 || !texture->Data || texture->Size)
                    return;
                const auto format = texture->Format;
                const auto color = (format >> 8) & 255;
                Columns = 1u << ((format >> 20) & 15);
                Lines = 1u << ((format >> 24) & 15);
                if (Columns > 1024 || Lines > 1024 || (color != 0xC && color != 0xE && color != 0xF))
                    return;
                if (auto info = foundry::host::nv2a::GetTextureFormatInfo(color))
                {
                    const auto size = foundry::host::nv2a::LevelBytes(*info, Columns, Lines, 1);
                    const GPointer<const std::byte> data(texture->Data | 0x80000000u);
                    foundry::host::nv2a::DecodeLevel(*info, { data.Get(), size }, Columns, Lines, 1, 0, {}, Pixels);
                }
            }

            /// @param u Horizontal texture coordinate.
            /// @param v Vertical texture coordinate.
            /// @param light Interpolated intensity.
            /// @return Opaque texel or a lit silhouette for an unrecognized material.
            std::uint32_t Shade(float u, float v, float light) const noexcept
            {
                if (Pixels.empty())
                    return 0xFF000000u | (static_cast<unsigned>(light * 255.f) * 0x010101u);
                const auto x = static_cast<unsigned>((u - std::floor(u)) * static_cast<float>(Columns)) & (Columns - 1);
                const auto y = static_cast<unsigned>((v - std::floor(v)) * static_cast<float>(Lines)) & (Lines - 1);
                const auto texel = Pixels[y * Columns + x];
                const auto channel = [&](unsigned shift)
                {
                    const auto albedo = static_cast<float>((texel >> shift) & 255);
                    return static_cast<unsigned>(std::min(255.f, albedo * (.72f + light * .39f) + light * 16.f)) << shift;
                };
                return 0xFF000000u | channel(16) | channel(8) | channel(0);
            }
        };

        /// Temporary supersampled depth and lighting. No graphics API or frames in flight are accessed.
        struct Surface
        {
            /// Nearest covered point of one supersampled texel.
            struct Sample
            {
                float Depth = -std::numeric_limits<float>::max(); ///< Closest surface.
                std::uint32_t Ink = 0;                            ///< Zero outside the silhouette.
            };

            Diffuse Material;                                                ///< Decoded pickup surface.
            std::vector<Sample> Samples = std::vector<Sample>(Pitch * Rows); ///< Released after the icon is uploaded.

            /// @param a First corner.
            /// @param b Second corner.
            /// @param c Third corner.
            void Draw(Vertex a, Vertex b, Vertex c)
            {
                const float bx = b.X - a.X, by = b.Y - a.Y, cx = c.X - a.X, cy = c.Y - a.Y;
                const float det = bx * cy - by * cx;
                if (std::abs(det) < .001f)
                    return;
                const int x0 = std::max(0, static_cast<int>(std::min({ a.X, b.X, c.X })));
                const int y0 = std::max(0, static_cast<int>(std::min({ a.Y, b.Y, c.Y })));
                const int x1 = std::min(static_cast<int>(Pitch - 1), static_cast<int>(std::max({ a.X, b.X, c.X })));
                const int y1 = std::min(static_cast<int>(Rows - 1), static_cast<int>(std::max({ a.Y, b.Y, c.Y })));
                for (int y = y0; y <= y1; ++y)
                    for (int x = x0; x <= x1; ++x)
                    {
                        const float dx = static_cast<float>(x) + .5f - a.X, dy = static_cast<float>(y) + .5f - a.Y;
                        const float u = (dx * cy - dy * cx) / det, v = (dy * bx - dx * by) / det;
                        if (u < 0 || v < 0 || u + v > 1)
                            continue;
                        const float z = a.Z + (b.Z - a.Z) * u + (c.Z - a.Z) * v;
                        auto& sample = Samples[static_cast<unsigned>(y) * Pitch + static_cast<unsigned>(x)];
                        if (z > sample.Depth)
                        {
                            const auto coord = [&](unsigned i)
                            {
                                return a.UV[i] + (b.UV[i] - a.UV[i]) * u + (c.UV[i] - a.UV[i]) * v;
                            };
                            const float light = a.Light + (b.Light - a.Light) * u + (c.Light - a.Light) * v;
                            sample = { z, Material.Shade(coord(0), coord(1), light) };
                        }
                    }
            }

            /// @param x Output column.
            /// @param y Output row.
            /// @return Straight alpha BGRA for native menu sampling.
            std::uint32_t Pixel(unsigned x, unsigned y) const noexcept
            {
                unsigned red = 0, green = 0, blue = 0;
                unsigned count = 0;
                for (unsigned row = 0; row < Scale; ++row)
                    for (unsigned column = 0; column < Scale; ++column)
                    {
                        const auto value = Samples[(Scale * y + row) * Pitch + x * Scale + column].Ink;
                        blue += value & 255;
                        green += (value >> 8) & 255;
                        red += (value >> 16) & 255;
                        count += value > 0;
                    }
                if (!count)
                    return 0;
                return (count * 255 / (Scale * Scale) << 24) | (red / count << 16) | (green / count << 8) | (blue / count);
            }
        };

        /// @param value Seven bits of a texel coordinate.
        /// @return Even bits of the corresponding Morton index.
        constexpr unsigned Spread(unsigned value) noexcept
        {
            value = (value | value << 4) & 0x0F0F;
            value = (value | value << 2) & 0x3333;
            return (value | value << 1) & 0x5555;
        }

        /// @param surface Finished samples.
        /// @return Address of an immutable native texture owned by the running title.
        std::uint32_t Texture(const Surface& surface)
        {
            constexpr unsigned Header = 128;             ///< Pixel alignment in the contiguous window.
            constexpr std::uint32_t Format = 0x07810621; ///< A8R8G8B8, one 256 x 128 level.
            const auto block = black::Kernel::MmAllocateContiguousMemory(Header + Width * Height * 4);
            if (!block)
                return 0;
            auto header = block.As<foundry::interface::TextureHeader>();
            *header = { 0x00040001, block.GetAddress() + Header - 0x80000000u, 0, Format, 0 };
            auto* output = (block + Header).As<std::uint32_t>().Get();
            for (unsigned y = 0; y < Height; ++y)
                for (unsigned x = 0; x < Width; ++x)
                    output[Spread(x) | (Spread(y) << 1)] = surface.Pixel(x, y);
            return block.GetAddress();
        }
    }

    std::uint32_t ItemArt::Get(Item item, bool suppressed, const black::Character* carrier)
    {
        const auto key = Key(item, suppressed);
        if (key >= textures.size() || !black::Kernel::MmAllocateContiguousMemory)
            return 0;
        if (textures[key])
            return textures[key];
        const auto model = Model(item, carrier);
        if (!model || !model->Meshes || !model->Count || model->Count > 4)
            return 0;
        const auto& mesh = model->Meshes[model->Count - 1];
        const auto source = mesh.Vertices();
        if (source.empty())
            return 0;
        std::vector<Vertex> vertices;
        vertices.reserve(source.size() + (suppressed ? 2 * Sides + 1 : 0));
        for (const auto& input : source)
            vertices.push_back(Project(input, item.Kind == ItemKind::Weapon));
        if (suppressed && item.Kind == ItemKind::Weapon)
            Attach(item.ID, source, vertices);
        float left = 100, right = -100, top = 100, bottom = -100;
        for (const auto& v : vertices)
        {
            if (!std::isfinite(v.X) || !std::isfinite(v.Y) || !std::isfinite(v.Z) || !std::isfinite(v.UV[0]) || !std::isfinite(v.UV[1]))
                return 0;
            left = std::min(left, v.X);
            right = std::max(right, v.X);
            top = std::min(top, v.Y);
            bottom = std::max(bottom, v.Y);
        }
        if (right - left < .001f || bottom - top < .001f || right - left > 10 || bottom - top > 10)
            return 0;
        const float scale = std::min((Pitch - 16.f) / (right - left), (Rows - 16.f) / (bottom - top));
        for (auto& v : vertices)
        {
            v.X = (v.X - (left + right) * .5f) * scale + Pitch * .5f;
            v.Y = (v.Y - (top + bottom) * .5f) * scale + Rows * .5f;
        }
        Surface surface{ Diffuse(*model) };
        for (unsigned i = 0; i < mesh.Count; ++i)
        {
            const auto& strip = mesh.Draws[i];
            if (strip.Primitive != 6 || strip.Count > 32768 || !strip.Indices)
                return 0;
            for (std::size_t j = 2; j < strip.Count; ++j)
            {
                const auto a = strip.Indices[j - 2], b = strip.Indices[j - 1], c = strip.Indices[j];
                if (a != b && a != c && b != c && std::max({ a, b, c }) < source.size())
                    surface.Draw(vertices[a], vertices[b], vertices[c]);
            }
        }
        if (vertices.size() > source.size())
        {
            surface.Material.Pixels.clear();
            for (unsigned i = 0; i < Sides; ++i)
            {
                const auto a = source.size() + 2 * i;
                const auto b = source.size() + 2 * ((i + 1) % Sides);
                surface.Draw(vertices[a], vertices[a + 1], vertices[b]);
                surface.Draw(vertices[b], vertices[b + 1], vertices[a + 1]);
                surface.Draw(vertices[a + 1], vertices[b + 1], vertices.back());
            }
        }
        textures[key] = Texture(surface);
        return textures[key];
    }
}
