#pragma once

#include <multiplayer/campaign/WeaponCue.hpp>

#include <foundry/GPointer.hpp>

#include <unordered_map>

namespace black
{
    struct Character;
    struct PlayRequest;
    struct SoundSample;
    struct SoundSystem;
    struct SoundTicket;
}

namespace multiplayer::campaign
{
    /// Positional equipment sounds on the local title thread, independent of shot replication.
    class WeaponFoley
    {
    public:
        /// @param body Verified live partner. Its position supplies the source, never a remote joint.
        /// @param sounds Events from the equipped model in the mounted game.
        /// @param events Recently crossed equipment markers.
        void Play(const black::Character& body, const WeaponSounds& sounds, std::span<const WeaponCue> events);

    private:
        /// @param audio Current level sound system.
        /// @param sounds Current weapon bank.
        /// @param cue Validated local event.
        /// @return An owned driver sample or a borrowed sample in this level's dictionary.
        foundry::GPointer<const black::SoundSample> Resolve(const black::SoundSystem& audio, const WeaponSounds& sounds, const WeaponCue& cue);

        std::unordered_map<std::uint64_t, foundry::GPointer<black::SoundSample>> samples; ///< At most one allocation per local equipment sound.
        foundry::GPointer<black::PlayRequest> request;                                    ///< Title scratch reused for synchronous submissions.
        foundry::GPointer<black::SoundTicket> ticket;                                     ///< Submit writes the result into this block.
    };
}
