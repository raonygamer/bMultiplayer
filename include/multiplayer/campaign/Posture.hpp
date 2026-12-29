#pragma once

#include <multiplayer/API.hpp>
#include <multiplayer/Export.hpp>

#include <foundry/black/Muzzle.hpp>

#include <span>

namespace multiplayer::campaign
{
    /// Moves the upper body toward the simulated eye before solving the hands and weapon.
    struct MULTIPLAYER_API Posture
    {
        /// @param pose Private render palette in character space.
        /// @param joints Logical soldier joints mapped to that palette.
        /// @param displacement Horizontal eye offset in character space.
        /// @return Whether the stance changed. Invalid and centred poses are left alone.
        static bool Follow(std::span<black::MuzzleTransform> pose, std::span<const std::int32_t> joints, Vector displacement) noexcept;
    };
}
