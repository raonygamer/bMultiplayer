#pragma once

#include <foundry/black/PickupModel.hpp>
#include <multiplayer/Export.hpp>

#include <span>
#include <vector>

/// Campaign presentation built from the player's mounted game.
namespace multiplayer::campaign
{
    struct ClipPose;

    /// Render-only first-person detail in the trigger wrist's barrel-aligned frame.
    struct MULTIPLAYER_API WeaponDetail
    {
        std::vector<black::PickupVertex> Vertices; ///< Compact rigid vertices shared by both triangle lists.
        std::vector<std::uint16_t> Body;           ///< Receiver and fixed parts.
        std::vector<std::uint16_t> Magazine;       ///< Removable magazine and its children, seated in the same frame.
        black::PickupTexture Texture = {};         ///< Unbound texture header. Set Data when uploading the pixels.
        std::vector<std::byte> Pixels;             ///< Original compressed blocks owned by this detail.

        /// Reads and seats the weapon without the first-person arms.
        ///
        /// @param bundle First-person .db bytes before relocation.
        /// @param rest Seated pose from this bundle, with Gun at the trigger wrist and Barrel at the receiver.
        /// @param magazine Detachable palette joint, or zero to keep the whole weapon rigid.
        /// @return An owned model, empty for malformed data or an unsupported layout.
        static WeaponDetail Read(std::span<const std::byte> bundle, const ClipPose& rest, unsigned magazine);
    };
}
