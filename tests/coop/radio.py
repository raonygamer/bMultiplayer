"""Push-to-talk over real game sockets and the SDL file driver. No system microphone."""

from array import array
import math
import time


RATE = 48000
BLOCK = RATE // 50
TONES = {"One": 733, "Two": 1367}


def synthetic(client):
    """Give each participant a different mono signal and its own isolated stereo output."""
    frequency = TONES[client.name]
    source = client.root / "microphone.f32"
    period = array("f", (.32 * math.sin(math.tau * frequency * i / RATE) for i in range(RATE)))
    with source.open("wb") as f:
        for _ in range(4):
            period.tofile(f)
    return {"SDL_AUDIO_DRIVER": "disk", "SDL_AUDIO_DISK_INPUT_FILE": str(source),
            "SDL_AUDIO_DISK_OUTPUT_FILE": str(client.root / "radio.f32")}


def measure(file, start, frequency):
    """Amplitude of the sender's carrier over successive 20 ms blocks of the final mix."""
    with file.open("rb") as f:
        f.seek(start)
        samples = array("f")
        samples.frombytes(f.read())
    reference = [complex(math.cos(phase), math.sin(phase))
                 for phase in (math.tau * frequency * i / RATE for i in range(BLOCK))]
    for offset in range(0, len(samples) - 2 * BLOCK + 1, 2 * BLOCK):
        channel = samples[offset:offset + 2 * BLOCK:2]
        yield 2 * abs(sum(a * b for a, b in zip(channel, reference))) / BLOCK


def transmit(source, peer):
    """Check intelligible continuity, no local monitor, no stuck tail and no audio after release."""
    path = peer.root / "radio.f32"
    own = source.root / "radio.f32"
    start = path.stat().st_size
    monitor = own.stat().st_size
    source.key("k", 2.3)
    time.sleep(.45)
    frequency = TONES[source.name]
    heard = [level > .065 for level in measure(path, start, frequency)]
    echoed = [level > .065 for level in measure(own, monitor, frequency)]
    print(f"{source.name} to {peer.name}: {sum(heard)} speech blocks, {sum(echoed)} looped back", flush=True)
    assert 92 <= sum(heard) <= 121 and sum(echoed) <= 2
    assert sum(heard[-10:]) == 0
    first = heard.index(True)
    last = len(heard) - heard[::-1].index(True)
    assert last - first - sum(heard) < 9, "excessive dropouts in a local room"


def radio(party, ready, dedicated):
    """Use the real binding and default audio backend, including while a menu owns input."""
    party.audio = synthetic
    if dedicated:
        server = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic", "level": 3, "difficulty": 1})
        server.logged("multiplayer: dedicated 127.")
        first = party.add("One")
        server.logged("multiplayer: dedicated mission 3 difficulty 1", 40)
        first.join()
        assert not (server.root / "radio.f32").exists()
    else:
        first = party.add("One", host=True)
        first.enter(3)
        server = first
    second = party.add("Two")
    second.join()
    ready(first, second)
    assert server.call("enemy", action="freeze_all", enabled=True)["ok"]
    transmit(second, first)
    transmit(first, second)
    second.key("i")
    time.sleep(.45)
    path = first.root / "radio.f32"
    start = path.stat().st_size
    second.key("k", .6)
    second.key("Escape")
    time.sleep(.35)
    assert max(measure(path, start, TONES[second.name])) < .065, "inventory leaked push-to-talk"
    print("Inventory captured input without opening the microphone", flush=True)
