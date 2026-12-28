#include <multiplayer/campaign/WeaponFoley.hpp>

#include <foundry/GAllocator.hpp>
#include <foundry/black/Character.hpp>
#include <foundry/black/FrontEnd.hpp>
#include <foundry/black/Sound.hpp>
#include <foundry/black/SoundQueue.hpp>
#include <foundry/game/PositionalSample.hpp>

#include <algorithm>

namespace multiplayer::campaign
{
    using foundry::GAllocator;
    using foundry::GPointer;

    GPointer<const black::SoundSample> WeaponFoley::Resolve(const black::SoundSystem& audio, const WeaponSounds& sounds, const WeaponCue& cue)
    {
        if (cue.Shared)
        {
            // This dictionary changes with the level. Never cache its addresses.
            if (!audio.Output || !audio.Output->Foley || !audio.Output->Foley->Dictionary)
                return nullptr;
            const auto values = audio.Output->Foley->Dictionary->Find(cue.Key);
            return values.empty() ? nullptr : GPointer<const black::SoundSample>::Of(&values.front());
        }
        if (const auto known = samples.find(cue.Key); known != samples.end())
            return known->second;
        const auto wave = std::ranges::find(sounds.Waves, cue.Key, &WeaponWave::Key);
        if (wave == sounds.Waves.end())
            return nullptr;
        const auto sample = foundry::game::CreatePositionalSample({ wave->Key, wave->Rate, black::WaveBank::Codec::ADPCM, 4, 1, wave->Data });
        samples.emplace(cue.Key, sample);
        return sample;
    }

    void WeaponFoley::Play(const black::Character& body, const WeaponSounds& sounds, std::span<const WeaponCue> events)
    {
        using black::PlayRequest;
        using black::SoundQueue;
        if (events.empty() || !SoundQueue::Submit || !PlayRequest::Defaults)
            return;
        auto* audio = black::SoundSystem::Get();
        if (!audio || !audio->Device || !audio->Effects.Culler || !audio->Effects.Available)
            return;
        if (!request)
            request = GAllocator::Allocate<PlayRequest>();
        if (!ticket)
            ticket = GAllocator::Allocate<black::SoundTicket>();
        if (!request || !ticket)
            return;
        for (const auto& cue : events)
        {
            const auto sample = Resolve(*audio, sounds, cue);
            if (!sample || !sample->Data)
                continue;
            // The character cue at USA 0x14D8CC uses the positional one-shot
            // queue. Keep its distance attenuation, level mix and voice limits.
            *request = *PlayRequest::Defaults.Get();
            request->Position = body.Position;
            request->Position[1] += body.Crouch ? .92f : 1.31f;
            request->Velocity = {};
            request->Sample = sample;
            request->Gain = 1.f;
            request->Level = 1.f;
            request->Pitch = 1.f;
            request->Group = PlayRequest::WorldFoleyGroup;
            request->MinDistance = 5.f;
            request->MaxDistance = 35.f;
            request->Fields = PlayRequest::PositionField | PlayRequest::VelocityField | PlayRequest::SampleField | PlayRequest::GainField |
                              PlayRequest::LevelField | PlayRequest::PitchField | PlayRequest::GroupField | PlayRequest::MinDistanceField | PlayRequest::MaxDistanceField;
            *ticket = {};
            SoundQueue::Submit(GPointer<SoundQueue>::Of(&audio->Effects), ticket, request);
        }
    }
}
