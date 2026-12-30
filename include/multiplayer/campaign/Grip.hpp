#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/API.hpp>

#include <foundry/game/Kinematics.hpp>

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

    /// Two-link arm with a fixed-length shoulder and forearm, solved in character space.
    struct MULTIPLAYER_API Grip
    {
        Vector Elbow = {};          ///< New elbow preserving both segment lengths.
        Vector Wrist = {};          ///< Support wrist at the firing hand.
        foundry::game::Swing Upper; ///< Shoulder rotation.
        foundry::game::Swing Lower; ///< Elbow rotation.
        foundry::game::Swing Hand;  ///< Palm rotation around the grip.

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
