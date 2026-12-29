#pragma once

#include <multiplayer/Export.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace multiplayer::campaign
{
    /// Playhead of a first-person action. No sample identifier is ever sent by a peer.
    struct MULTIPLAYER_API ActionTime
    {
        std::uint16_t Clip = 0; ///< Numeric suffix of a weapon action, zero when idle.
        std::uint16_t Tick = 0; ///< Position in quarter ticks of the native 60 Hz animation.

        /// @param name Bounded name of the active animation controller action.
        /// @param cursor Native, unscaled clip position.
        /// @return Clip and time if the action can carry equipment sounds, otherwise idle.
        static ActionTime At(std::string_view name, float cursor) noexcept;

        /// @return True for bounded playback of a known action or the idle sentinel.
        bool Valid() const noexcept;
    };

    /// Authored equipment event from the local first-person animation bank.
    struct WeaponCue
    {
        ActionTime Time;   ///< Actual position of the trigger in the clip.
        std::uint64_t Key; ///< Local dictionary key.
        bool Shared;       ///< Use the current level's character bank instead of a gun's split bank.
    };

    /// A compressed mono sample retained until the title can register it.
    struct WeaponWave
    {
        std::uint64_t Key;           ///< Local wave name.
        std::uint32_t Rate;          ///< Native sampling rate.
        std::vector<std::byte> Data; ///< Xbox ADPCM blocks, without bank padding.
    };

    /// A bounded timeline of character and weapon sounds for one model.
    struct MULTIPLAYER_API WeaponSounds
    {
        std::vector<WeaponCue> Events; ///< Sorted by action, then trigger time.
        std::vector<WeaponWave> Waves; ///< Only samples referenced by an equipment marker.

        /// @param bank Bounded animation section.
        /// @param clip Numeric first-person action.
        /// @param markers Offset of the trigger array in the section.
        /// @param count Number of trigger records.
        /// @param last Final tick of this track.
        /// @param scale Duration multiplier of the enclosing action.
        void Read(std::span<const std::byte> bank, std::uint16_t clip, std::uint32_t markers, std::uint32_t count, float last, float scale);

        /// @param index Sound dictionary inside the .db.
        /// @param samples Companion .wdd from the same level.
        void Bind(std::span<const std::byte> index, std::span<const std::byte> samples);
    };

    /// One listener's playhead per partner. A late packet cannot replay an entire reload.
    class MULTIPLAYER_API CueTrack
    {
    public:
        /// @param now Local clock at a confirmed discharge, in milliseconds.
        /// @note Only server shots can cover the two mechanical sounds of a firing cycle.
        void Discharge(std::uint64_t now) noexcept;

        /// @param events Authored triggers in clip and time order.
        /// @param action Playhead of the rendered hands.
        /// @param now Local clock in milliseconds.
        /// @return Newly crossed triggers, in playback order, bounded by the local sound budget.
        std::span<const WeaponCue> Advance(std::span<const WeaponCue> events, ActionTime action, std::uint64_t now) noexcept;

    private:
        static constexpr unsigned Burst = 4;     ///< Maximum triggers from a single animation update.
        static constexpr unsigned Interval = 80; ///< Milliseconds per unconfirmed cue.
        ActionTime previous{};                   ///< Previous playhead in the same weapon and load.
        std::uint64_t updated = 0;               ///< Last local playback time.
        std::uint64_t firing = 0;                ///< Last locally confirmed fire event.
        unsigned parts = 0;                      ///< Firing triggers still covered by recent discharges.
        std::uint64_t next = 0;                  ///< Earliest time a full burst of cues can be admitted again.
    };
}
