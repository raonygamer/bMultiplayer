#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/ArmPose.hpp>
#include <multiplayer/campaign/WeaponModel.hpp>

#include <foundry/black/Character.hpp>
#include <foundry/black/Muzzle.hpp>
#include <foundry/black/PickupModel.hpp>

namespace multiplayer::campaign
{
    struct ClipPose;

    /// Held gun and detachable magazine. The native renderer retains the
    /// mesh descriptors and world frame on its own frame list.
    class MULTIPLAYER_API WeaponParts
    {
    public:
        /// Character-local instances pointing into the selected stage model.
        struct Attachment
        {
            black::WeaponFrame Frame;         ///< Animated magazine locator.
            black::CharacterAttachments Gun;  ///< Original locator with the magazine omitted.
            black::CharacterAttachments Clip; ///< Magazine only.
        };

        /// @param key Equipped resource key.
        /// @param rig First-person skeleton after the shot and reload clips have been sampled.
        /// @param wrist Trigger joint in view-model space.
        /// @param support Support hand before the weapon offset is applied.
        /// @return Motion relative to the seated magazine, or identity.
        static Joint Sample(std::uint64_t key, const black::WeaponRig& rig, Vector wrist, const black::MuzzleTransform& support) noexcept;

        /// @param key Equipped weapon key.
        /// @return Palette index of the detachable part, zero when fixed.
        static unsigned Bone(std::uint64_t key) noexcept;

        /// @param key Equipped weapon key.
        /// @param frame Hands and magazine from the same source key.
        /// @param phase Reload time in 60 Hz ticks.
        /// @return Magazine transform relative to its seat on the world model.
        static Joint Sample(std::uint64_t key, const ClipPose& frame, float phase) noexcept;

        /// @param key Equipped weapon key.
        /// @param model Resolved attachment obtained from the game.
        void Prepare(std::uint64_t key, foundry::GPointer<const void> model);
        /// Drop references to a level's dictionaries before their addresses can be reused.
        void Reset() noexcept;

        /// @param source Current attachment on the world model.
        /// @param motion Magazine relative to the rest pose.
        /// @param model Matching first-person detail for a nearby partner, empty for normal equipment.
        /// @param output Two attachment descriptors on this character's current skin frame.
        /// @return Whether the split model is ready to submit.
        bool Place(const black::CharacterAttachments& source, const Joint& motion, const WeaponModel::Selection& model, Attachment& output) const noexcept;

    private:
        struct Geometry;
        foundry::GPointer<Geometry> geometry;   ///< Shared between actors holding the same weapon.
        foundry::GPointer<const void> original; ///< Borrowed model for this level.
    };
}
