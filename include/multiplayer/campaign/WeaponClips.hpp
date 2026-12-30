#pragma once

#include <multiplayer/Export.hpp>

#include <multiplayer/campaign/ArmPose.hpp>

#include <span>
#include <vector>

namespace multiplayer::campaign
{
    /// Weapon-space joints sampled from a first-person animation in a mounted weapon bundle.
    struct MULTIPLAYER_API ClipPose
    {
        Joint Gun;       ///< Animated barrel basis at the trigger wrist.
        Joint Support;   ///< Support palm in the same space.
        Joint Magazine;  ///< Magazine locator before correction for the world model.
        Joint Trigger{}; ///< Firing wrist before the animated barrel transform.
        Joint Barrel{};  ///< Root of the weapon skin, before the muzzle locator.

        /// @param a Preceding key.
        /// @param b Following key.
        /// @param t Fractional key interval.
        /// @return Both hands and the removable part at the same instant.
        static ClipPose Blend(const ClipPose& a, const ClipPose& b, float t) noexcept;
    };

    /// One authored action. Retains the hand and weapon transforms used by the soldier.
    struct MULTIPLAYER_API WeaponClip
    {
        std::vector<ClipPose> Keys; ///< Source poses at the clip's own sample rate.
        float Frames = 0.f;         ///< Length in the title's 60 Hz animation clock.
        float ReloadFrame = -1.f;   ///< Native ammunition transfer event, including launchers, or negative if absent.
        float Stride = 0.f;         ///< Animation ticks per key interval.

        /// @param interval Seconds between shots in the active server weapon table.
        /// @return Duration of a single firing take, bounded by the next legal shot.
        constexpr float ShotDuration(float interval) const noexcept
        {
            const float seconds = Frames / 60.f;
            return interval > 0.f && interval < seconds ? interval : seconds;
        }

        /// @param phase Animation ticks since this action started.
        /// @return Interpolated pose, clamped to the ends of this clip.
        ClipPose At(float phase) const noexcept;
    };

    /// Shell-fed reload in the animation's 60 Hz time base. A zero period denotes a magazine.
    struct ShellLoop
    {
        float Open = 0.f;     ///< Prepare to insert a round.
        float Period = 0.f;   ///< Time per shell.
        float Transfer = 0.f; ///< Transfer marker within each repetition.
        float Close = 0.f;    ///< Finish after the last shell or interruption.
    };

    /// First-person actions decoded once from the player's disc. No guest pointers survive a level change.
    struct MULTIPLAYER_API WeaponClips
    {
        std::array<WeaponClip, 4> Shots; ///< The pistols select one of four firing takes.
        unsigned Count = 0;              ///< Number of valid firing takes.
        ShellLoop Shells;                ///< Optional per-shell action.
        WeaponClip Reload;               ///< Whole magazine or shell loading action.
        WeaponSounds Sounds;             ///< Native equipment events for the same actions.

        /// @param bundle An unrelocated first-person .db read through the mounted disc.
        /// @param magazine Magazine bone selected for this model, or zero if none detaches.
        /// @param samples Companion .wdd if available.
        /// @return The validated clip set, empty for incomplete or unsupported bundles.
        static WeaponClips Read(std::span<const std::byte> bundle, unsigned magazine, std::span<const std::byte> samples = {});
    };
}
