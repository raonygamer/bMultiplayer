#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/Events.hpp>

namespace multiplayer::campaign
{
    /// Inputs consumed by BLACK when retiring a projectile.
    struct ProjectileContact
    {
        Vector Position = {};   ///< World-space explosion origin.
        Vector Direction = {};  ///< Direction used by the impact effect.
        bool Detonate = false;  ///< Apply the blast.
        bool Alternate = false; ///< Use the second native effect.
    };

    /// One launch, independent of the pool slot each machine allocated for it.
    class MULTIPLAYER_API Flight
    {
    public:
        /// How to run a guest's next native update.
        enum class Step
        {
            Advance, ///< Continue BLACK's trajectory.
            Hold,    ///< Local contact preceded the host's answer.
            Finish,  ///< Use the resolved contact exactly once.
        };

        /// @param actor Original shooter.
        /// @param id Participant incarnation and launcher serial, or zero for an untracked shot.
        Flight(std::uint8_t actor = Unassigned, std::uint64_t id = 0) noexcept;

        /// @return Whether this slot has a network launch.
        bool Active() const noexcept;

        /// @param hit Result from the host's native collision.
        /// @return Host report to send to every participant including the shooter.
        Event Report(const ProjectileContact& hit) const noexcept;

        /// @param event Host answer for the current attempt.
        /// @return Whether the report matches this launch and was accepted.
        bool Confirm(const Event& event) noexcept;

        /// @param hit First contact on the guest.
        /// @return True when the shot may retire immediately with Result().
        bool Stop(const ProjectileContact& hit) noexcept;

        /// @param position Guest projectile origin before this update.
        /// @param velocity Current flight velocity.
        /// @param delta Simulation seconds for this update.
        /// @return Whether to continue, wait at local contact or retire the shot.
        Step Update(const std::array<float, 4>& position, const std::array<float, 4>& velocity, float delta) noexcept;

        /// @return Host contact when available, otherwise the saved local hit.
        const ProjectileContact& Result() const noexcept;

    private:
        ProjectileContact contact; ///< Frozen native input, replaced by a host answer.
        std::uint64_t tag;         ///< Distinguishes reused native slots and reconnects.
        float elapsed = 0;         ///< Simulation time since the first contact on either machine.
        std::uint8_t shooter;      ///< Original slot, distinct from the sender of the report.
        bool stopped = false;      ///< Local geometry has been hit.
        bool confirmed = false;    ///< Host result available.
    };
}
