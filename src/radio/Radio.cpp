#include <multiplayer/radio/Radio.hpp>

#include <multiplayer/radio/RadioWorker.hpp>
#include <multiplayer/radio/RoomProbe.hpp>

#include <foundry/black/Game.hpp>
#include <multiplayer/session/Session.hpp>

#include <algorithm>

namespace multiplayer::radio
{
    using namespace foundry::host::platform;
    using protocol::Voice;

    namespace
    {
        /// @param point World point or direction from a BLACK camera.
        /// @return DirectSound coordinates. Looking along positive Z, BLACK's
        ///         projection places positive X on the left of the screen,
        ///         whereas DirectSound derives positive X as the right ear.
        Vector AudioSpace(Vector point) noexcept
        {
            point[0] = -point[0];
            return point;
        }

        /// @param session Current game.
        /// @param local Local player in the listener's unit.
        /// @param eye Rendered camera including the spectator offset.
        /// @return Positions for this unit only. Missing or transitioning peers use radio.
        SoundField Locate(session::Session& session, const Player* local, const ViewFrame* eye)
        {
            SoundField field;
            if (!local || !local->Ready || local->Joining || !eye)
                return field;
            std::ranges::copy(AudioSpace((*eye)[3]), field.Listener.Position);
            std::ranges::copy(AudioSpace((*eye)[2]), field.Listener.Front);
            std::ranges::copy(AudioSpace((*eye)[1]), field.Listener.Top);
            for (std::uint8_t i = 0; i < Capacity; ++i)
            {
                const auto* peer = session.GetPlayer(i);
                if (!peer || !peer->Ready || peer->Joining || peer->Unit != local->Unit || peer->Level != local->Level)
                    continue;
                field.Nearby |= 1u << i;
                field.Heads[i] = AudioSpace(peer->View[3]);
            }
            return field;
        }
    }

    Radio::Radio(const AudioOutput* host, foundry::host::apu::Mixer* mixer) :
        output(host),
        bus(mixer)
    {
    }

    Radio::~Radio() = default;

    void Radio::Update(session::Session& network, bool pressed, const Preferences& preferences, const ViewFrame* listener)
    {
        const auto room = network.GetRoom();
        const auto local = room.GetLocalPlayer();
        const auto occupant = local < Capacity && (room.Members & room.Playable() & ~(1u << local)) ? network.GetParticipant(local) : 0;
        if (!output || !output->IsAudible())
        {
            status = { pressed && occupant ? Microphone::Unavailable : Microphone::Closed, 0, false };
            return;
        }
        if (!worker)
        {
            if (!occupant)
                return;
            worker = std::make_unique<RadioWorker>(*output, bus);
        }
        auto& audio = *worker;
        bool wake = false;
        if (occupant != owner)
        {
            blocked = pressed && preferences.Input == Mode::PushToTalk;
            owner = occupant;
            if (probe)
                probe->Reset();
            held = sent = false;
            audio.Key = 0;
            audio.Connected = owner != 0;
            wake = true;
        }
        bool receiving = status.Speakers != 0;
        const auto listeners = network.GetSpeakers();
        bool changed = false;
        for (std::uint8_t slot = 0; slot < Capacity; ++slot)
        {
            const auto id = owner && preferences.Volume > 0.f && preferences.Levels[slot] > 0.f ? listeners[slot] : 0;
            if (id != audio.Occupants[slot].load(std::memory_order_relaxed))
            {
                audio.Occupants[slot] = id;
                changed = true;
            }
            if (listeners[slot])
                while (const auto frame = network.Listen(slot))
                    if (id)
                    {
                        wake |= audio.Inbound[slot].Push({ id, *frame });
                        receiving = true;
                    }
        }
        if (changed)
        {
            ++audio.Bridge.Revision;
            wake = true;
        }

        const auto now = RadioWorker::Time();
        if (microphone != preferences.Device)
        {
            microphone = preferences.Device;
            audio.Key = 0;
            if (sent)
                network.Speak(Voice{ ++serial });
            held = sent = false;
            wake = true;
        }
        // Close a stale lease before the next capture. Only manual transmit requires a fresh press.
        const bool expired = held && now >= audio.Until.load(std::memory_order_relaxed);
        blocked = pressed && preferences.Input == Mode::PushToTalk && (blocked || expired);
        pressed = pressed && owner && !expired && !blocked && preferences.Input != Mode::ListenOnly;
        // Sample at most once per 10 ms during speech, with an immediate snapshot at each new press.
        if (owner && (changed || held != pressed || ((wake || pressed || status.Speakers) && now - sampled >= 10)))
        {
            const auto* player = network.GetPlayer(local);
            if (!listener && player)
                listener = &player->View;
            auto field = Locate(network, player, listener);
            if (preferences.Reverb > 0.f && (!bus || !bus->HasRoom()) && field.Nearby)
            {
                // Trace only when receiving speech, and never while the world is being replaced.
                auto* world = receiving ? black::World::Get() : nullptr;
                if (world && !world->Transition && listener)
                {
                    if (!probe)
                        probe = std::make_unique<RoomProbe>();
                    field.Environment = probe->Measure(*world, (*listener)[3], now);
                }
                else if (probe && !receiving)
                    field.Environment = probe->GetSpace();
            }
            else if (probe)
                probe->Reset();
            audio.Publish({ preferences, field });
            sampled = now;
        }
        if (pressed)
            audio.Until.store(now + 250, std::memory_order_relaxed);
        if (held != pressed)
        {
            held = pressed;
            if (pressed && !++press)
                ++press;
            audio.Key = held ? press : 0;
            if (!held && sent)
            {
                network.Speak(Voice{ ++serial });
                sent = false;
            }
            wake = true;
        }
        RadioWorker::Fragment encoded;
        while (audio.Outbound.Pop(encoded))
        {
            if (held && encoded.Generation == press)
            {
                encoded.Frame.Serial = ++serial;
                const bool delivered = network.Speak(encoded.Frame);
                sent = encoded.Frame.Size > 1 && (sent || delivered);
            }
        }
        if (wake)
            audio.Wake();
        status.Input = held ? audio.Input.load() : Microphone::Closed;
        if (held && status.Input == Microphone::Closed)
            status.Input = Microphone::Opening;
        status.Speakers = owner ? audio.Bridge.Speakers.load() : 0;
        status.Silent = owner && audio.Silent;
        status.Direct = status.Speakers & audio.Bridge.Direct.load();
    }
}
