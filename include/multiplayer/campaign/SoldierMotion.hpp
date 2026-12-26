#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Grip.hpp>
#include <multiplayer/campaign/Loadouts.hpp>
#include <multiplayer/campaign/WeaponClips.hpp>

namespace multiplayer::campaign
{
    /// One soldier's clip clock. Every time value belongs to the level, so host pause stops the pose.
    class MULTIPLAYER_API SoldierMotion
    {
    public:
        /// @param identity Native spawn identity.
        /// @param weapon Held weapon resource.
        /// @param time World clock in seconds.
        /// @return True on a new incarnation, equipment change or level restart.
        bool Bind(Identity identity, std::uint64_t weapon, float time) noexcept;

        /// @param time Time of an actual discharge, independent of the AI's trigger.
        /// @param interval Interval of this fire mode in seconds.
        /// @param rounds Magazine counter used to select a repeatable firing take.
        void Fire(float time, float interval, unsigned rounds) noexcept;

        /// @param clips First-person actions of the current weapon.
        /// @param time The initial request, before the AI refills its magazine.
        void Reload(const WeaponClips& clips, float time) noexcept;

        /// @param clips First-person actions of the current weapon.
        /// @param time Simulation time in seconds.
        /// @param reload Whether the title is loading the weapon.
        /// @param aim Whether the weapon should be shouldered.
        /// @param rounds Current magazine count, to detect a refill between two draws.
        /// @param phase Source animation tick when reloading.
        /// @param frame Output joints before the magazine seat correction.
        /// @return Current hands and barrel, relative to the soldier's eye axes.
        ArmPose Sample(const WeaponClips& clips, float time, bool reload, bool aim, unsigned rounds, float& phase, ClipPose& frame) noexcept;

        /// @param time Simulation time in seconds.
        /// @param angles Body, torso, head yaw and head pitch in degrees.
        /// @param target Direction toward the AI weapon target, zero if absent.
        /// @param aiming Whether the sights are raised.
        /// @return World-space view axes for the arm solver.
        Joint Sight(float time, const std::array<float, 4>& angles, Vector target, bool aiming) noexcept;

        SupportPath Reach; ///< Motion of the support hand around the belt.

    private:
        Identity owner{};       ///< Body using this brain slot.
        std::uint64_t key = 0;  ///< Held resource.
        float previous = 0.f;   ///< Previous simulation sample.
        float raised = 0.f;     ///< Shoulder transition.
        float turning = -1.f;   ///< Last update of the view axes.
        float yaw = 0.f;        ///< Unwrapped view yaw.
        float pitch = 0.f;      ///< View elevation.
        float shot = -10.f;     ///< Last confirmed discharge.
        float period = 0.f;     ///< Time between impulses.
        unsigned sequence = 0;  ///< Index in a multi-shot clip.
        unsigned take = 0;      ///< Stable variation per discharge.
        float loading = 0.f;    ///< Start time of the active reload.
        float length = 0.f;     ///< Duration chosen when the reload began.
        bool requested = false; ///< Edge detector for a continuous reload request.
        bool empty = false;     ///< Whether this magazine was seen empty.
    };
}
