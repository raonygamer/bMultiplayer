#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

namespace multiplayer::campaign
{
    /// Motion of the off-screen hand as it moves between the belt and the gun.
    class MULTIPLAYER_API SupportPath
    {
    public:
        /// @param target Desired wrist in soldier space, after grip corrections.
        /// @param changing Whether the hand is free to reach for a magazine.
        /// @param now Current presentation tick in milliseconds.
        /// @return Reach target with abrupt off-screen jumps removed.
        Vector Follow(Vector target, bool changing, std::uint64_t now) noexcept;

    private:
        Vector hand{};          ///< Last target accepted in this stance.
        std::uint64_t last = 0; ///< Last observed pose time.
        bool reaching = false;  ///< Finish the return even if the action just ended.
    };

    /// The shortest rotation between two bone directions.
    struct MULTIPLAYER_API Swing
    {
        /// @param from Direction in the original pose.
        /// @param to Direction in the corrected pose.
        /// @return False if there is no well-defined shortest rotation.
        bool Fit(Vector from, Vector to) noexcept;

        /// @param axis One basis vector of the original joint.
        /// @return Rotated basis vector.
        Vector Apply(Vector axis) const noexcept;

    private:
        Vector cross = {}; ///< Axis scaled by the sine of the rotation.
        float factor = 0;  ///< Reciprocal of one plus the cosine.
    };

    /// Two fixed lengths and a preferred direction for the elbow or knee.
    struct MULTIPLAYER_API Limb
    {
        Vector Hinge{}; ///< Solved elbow or knee.
        Vector End{};   ///< Reachable wrist or ankle.
        Swing Upper;    ///< Rotation at the shoulder or hip.
        Swing Lower;    ///< Rotation applied to the lower bone in character space.

        /// @param root Shoulder or hip position.
        /// @param hinge Original elbow or knee position.
        /// @param end Original wrist or ankle position.
        /// @param destination Desired hand or foot location.
        /// @param pole Direction in which the limb should bend.
        /// @return Whether both rotations and the reachable endpoint were found.
        bool Reach(Vector root, Vector hinge, Vector end, Vector destination, Vector pole) noexcept;
    };

    /// Two-link arm with a fixed-length shoulder and forearm, solved in character space.
    struct MULTIPLAYER_API Grip
    {
        Vector Elbow = {}; ///< New elbow preserving both segment lengths.
        Vector Wrist = {}; ///< Support wrist at the firing hand.
        Swing Upper;       ///< Shoulder rotation.
        Swing Lower;       ///< Elbow rotation.
        Swing Hand;        ///< Palm rotation around the grip.

        /// @param shoulder Animated shoulder.
        /// @param elbow Original elbow.
        /// @param wrist Original wrist.
        /// @param firing Wrist holding the gun.
        /// @param right Weapon's lateral axis towards the support hand.
        /// @param up Weapon's vertical axis.
        /// @param forward Barrel axis.
        /// @return True when the animated hand is on the rifle fore-end and a pistol grip is reachable.
        bool Solve(Vector shoulder, Vector elbow, Vector wrist, Vector firing, Vector right, Vector up, Vector forward) noexcept;
    };
}
