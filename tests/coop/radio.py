"""Push-to-talk over real game sockets and the SDL file driver. No system microphone."""

from array import array
import json
import math
import time

from focus import unfocused
from lobby import pause_game, press


RATE = 48000
BLOCK = RATE // 50
TONES = {"One": 733, "Two": 1367, "Three": 1051}


def synthetic(client):
    """Give each participant a different mono signal and its own isolated stereo output."""
    frequency = TONES[client.name]
    source = client.root / "microphone.f32"
    period = array("f", (.32 * math.sin(math.tau * frequency * i / RATE) for i in range(RATE)))
    with source.open("wb") as f:
        for _ in range(16):
            period.tofile(f)
    return {"SDL_AUDIO_DRIVER": "disk", "SDL_AUDIO_DISK_INPUT_FILE": str(source),
            "SDL_AUDIO_DISK_OUTPUT_FILE": str(client.root / "radio.f32")}


def measure(file, start, frequency, ear=0):
    """Amplitude of the sender's carrier over successive 20 ms blocks of the final mix."""
    with file.open("rb") as f:
        f.seek(start)
        samples = array("f")
        samples.frombytes(f.read())
    reference = [complex(math.cos(phase), math.sin(phase))
                 for phase in (math.tau * frequency * i / RATE for i in range(BLOCK))]
    for offset in range(0, len(samples) - 2 * BLOCK + 1, 2 * BLOCK):
        channel = samples[offset + ear:offset + 2 * BLOCK:2]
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


def activity_input(client):
    """Alternate speech and a quiet carrier below the gate. Never open real devices."""
    env = synthetic(client)
    settings = client.root / "mods/data/bmultiplayer/settings.json"
    settings.write_text(json.dumps({"bmultiplayer": {"voice_mode": 1 if client.name == "Two" else 2, "voice_threshold": -18}}))
    if client.name == "Two":
        with open(env["SDL_AUDIO_DISK_INPUT_FILE"], "wb") as f:
            high = array("f", (.32 * math.sin(math.tau * TONES["Two"] * i / RATE) for i in range(RATE)))
            low = array("f", (.07 * math.sin(math.tau * 2261 * i / RATE) for i in range(RATE)))
            for _ in range(60):
                high.tofile(f)
                low.tofile(f)
    return env


def impulse_input(client):
    """Follow every 220 ms tone with 280 ms of silence so the listener can measure the room."""
    env = synthetic(client)
    signal = array("f", (.32 * math.sin(math.tau * TONES[client.name] * i / RATE) if i < 11 * BLOCK else 0
                         for i in range(25 * BLOCK)))
    with open(env["SDL_AUDIO_DISK_INPUT_FILE"], "wb") as f:
        for _ in range(10):
            signal.tofile(f)
    return env


def reflections(host, guest):
    """The sender never changes. Only the listener controls the room and long-distance routing."""
    page = settings_path(host)
    rows = radio_rows(host, page)
    path = host.root / "radio.f32"

    def tail(*controls):
        changes = [{"row": row, "direction": 1 if n > 0 else -1} for row, n in controls for _ in range(abs(n))]
        assert host.call("option", path=page, changes=changes)["ok"]
        time.sleep(.3)
        start = path.stat().st_size
        guest.key("k", 3.2)
        time.sleep(.5)
        channels = (measure(path, start, TONES[guest.name], ear) for ear in (0, 1))
        bursts = [max(left, right) for left, right in zip(*channels)]
        # Anchor each burst to the first full-level frame. Ignore codec settling and room attack.
        starts = [i for i in range(2, len(bursts) - 18)
                  if bursts[i] > .16 and max(bursts[i - 2:i]) < .16]
        assert len(starts) >= 5, starts
        return sorted(max(bursts[i + 12:i + 16]) for i in starts)[len(starts) // 2]

    reverb = rows["ROOM REVERB"]["row"]
    distance = rows["LOCAL VOICE RANGE"]["row"]
    dry = tail((reverb, -13))
    local = tail((reverb, 20))
    remote = tail((distance, -10))
    centered = tail((reverb, -20))
    print(f"Listener tail, nearby dry/wet {dry:.4f}/{local:.4f}, radio dry/wet {centered:.4f}/{remote:.4f}")
    assert local > 2 * dry and remote > 2 * centered


def settings_path(client):
    """Resolve visible menu rows instead of depending on a module's insertion order."""
    category = next(entry["index"] for entry in client.call("settings") if entry["id"] == "sound")
    rows = client.call("settings", path=[category])["rows"]
    return [category, next(row["row"] for row in rows if row["label"] == "SQUAD RADIO")]


def radio_rows(client, page):
    """Resolve the live input selector and the settings that follow it by their labels."""
    return {entry["label"]: entry for entry in client.call("settings", path=page)["rows"]}


def menu_activity(host, guest, where):
    """Read the far end's mix while changing modes with the room already open."""
    page = settings_path(guest)
    path = host.root / "radio.f32"

    def mode(direction, name):
        assert guest.call("option", path=page, changes=[{"row": 0, "direction": direction}])["ok"]
        assert guest.call("settings", path=page)["rows"][0]["value"] == name
        time.sleep(.5)

    def audible(expected):
        start = path.stat().st_size
        time.sleep(2.45 if expected else 1.25)
        count = sum(value > .065 for value in measure(path, start, TONES["Two"]))
        assert (count >= 22 if expected else count == 0), (where, count, expected)

    audible(True)
    if where == "lobby":
        def background(enabled):
            row = radio_rows(guest, page)["BACKGROUND MIC"]["row"]
            assert guest.call("option", path=page, changes=[{"row": row, "direction": 1}])["ok"]
            assert radio_rows(guest, page)["BACKGROUND MIC"]["value"] == ("ON" if enabled else "OFF")
            time.sleep(.5)

        with unfocused(guest):
            audible(True)
            background(False)
            audible(False)
        audible(True)
        background(True)
        print("Voice activation followed BACKGROUND MIC across focus changes", flush=True)
    mode(1, "LISTEN ONLY")
    audible(False)
    mode(-1, "VOICE ACTIVATION")
    audible(True)
    print(f"Activation, listen only and activation again verified in {where}", flush=True)


def activity(host, guest):
    """Turn the listener in the live scene. Check both ears, long-range fallback and local privacy."""
    radio_page = settings_path(host)
    page = radio_rows(host, radio_page)
    assert page["VOICE MODE"]["value"] == "LISTEN ONLY" and "INPUT DEVICE" in page
    assert not page["MIC GAIN"]["available"] and not page["VOICE THRESHOLD"]["available"]
    assert page["LOCAL VOICE RANGE"]["value"] == "50 M"
    assert radio_rows(guest, radio_page)["VOICE THRESHOLD"]["available"]

    path = host.root / "radio.f32"
    origin = path.stat().st_size
    x, _, z = host.probe()["position"][:3]
    a, _, b = guest.probe()["position"][:3]
    toward = math.atan2(a - x, b - z)

    def turn(angle):
        host.look(toward + angle)
        time.sleep(.5)
        start = path.stat().st_size
        time.sleep(2.45)
        levels = [list(measure(path, start, TONES["Two"], ear)) for ear in (0, 1)]
        # Both ears share the same Opus frames and transport jitter.
        means = [sum(ear) / len(ear) for ear in levels]
        assert min(means) > .029, means
        return means

    # Check the visible side of the speaker, independently of the audio coordinate conversion.
    slot = guest.probe("lobby")["slot"]
    directions = set()
    for heading in (-math.pi / 2, math.pi / 2):
        left, right = turn(heading)
        side = host.probe("locomotion", slot=slot)["screen_side"]
        assert abs(side) > .1
        directions.add(side > 0)
        near, far = (right, left) if side > 0 else (left, right)
        assert near > 2 * far, (side, left, right)
    assert len(directions) == 2
    # Center the direct radio signal with the send off. Real reflections reach the ears at different times.
    assert host.call("option", path=radio_page, changes=([{"row": page["LOCAL VOICE RANGE"]["row"], "direction": -1}] * 10 +
                                                         [{"row": page["ROOM REVERB"]["row"], "direction": -1}] * 13))["ok"]
    left, right = turn(-math.pi / 2)
    assert abs(left - right) < .01, (left, right)
    # The 300 ms hangover and 40 ms pre-roll should preserve only the edges of each quiet second.
    quiet = list(measure(path, origin, 2261))
    windows = [sum(v > .019 for v in quiet[i:i + 100]) for i in range(0, len(quiet) - 99, 100)]
    assert windows and min(windows) >= 6 and max(windows) < 31, windows
    guest.key("i")
    time.sleep(.55)
    start = path.stat().st_size
    listener = guest.root / "radio.f32"
    monitor = listener.stat().st_size
    host.key("k", 2.1)
    assert sum(level > .065 for level in measure(path, start, TONES["Two"])) > 22, "inventory muted voice activation"
    assert max(measure(listener, monitor, TONES["One"])) < .065, "listen-only mode transmitted"
    guest.key("Escape")
    print("Near ear matches both screen sides, radio centered, voice activation in inventory, listen-only silent", flush=True)


def spectate(host, subject, speaker):
    """Use one stationary talker, then turn the watched player without turning the listener's body."""
    path = host.root / "radio.f32"
    slot = speaker.probe("lobby")["slot"]
    watched = subject.probe("lobby")["slot"]
    x, _, z = subject.probe()["position"][:3]
    a, _, b = speaker.probe()["position"][:3]
    toward = math.atan2(a - x, b - z)
    host.probe("down")
    host.wait(lambda: host.probe()["spectating"] == watched, "spectate second player", 10)
    host.key("Mouse1")
    host.key("Mouse1")
    host.wait(lambda: host.probe()["shoulder"] == 2, "switch to eye level", 3)

    directions = set()
    with speaker.holding("k"):
        for angle in (-.7, .7):
            subject.look(math.remainder(toward + angle, math.tau), -.14)
            time.sleep(.7)
            start = path.stat().st_size
            time.sleep(.65)
            side = host.probe("locomotion", slot=slot)["screen_side"]
            channels = [list(measure(path, start, TONES[speaker.name], ear)) for ear in (0, 1)]
            left, right = [sum(ear) / len(ear) for ear in channels]
            near, far = (right, left) if side > 0 else (left, right)
            assert abs(side) > .1 and near > max(.05, far * 1.2), (side, left, right)
            directions.add(side > 0)
            print(f"Spectator direction {side:.2f}, channels {left:.3f} / {right:.3f}", flush=True)
    assert len(directions) == 2


def menu_voice(speaker, peer, screen, transmit=True):
    """Identify actual received output during a menu, including the end of the talk burst."""
    path = peer.root / "radio.f32"
    start = path.stat().st_size
    speaker.key("k", .75)
    time.sleep(.4)
    heard = [level > .065 for level in measure(path, start, TONES[speaker.name])]
    assert heard and not any(heard[-6:]), (screen, "output never settled")
    assert (sum(heard) >= 18 if transmit else not any(heard)), (screen, speaker.name, sum(heard))
    print(f"{screen} {speaker.name} to {peer.name} heard {sum(heard)} blocks", flush=True)


def menu_levels(speaker, listener):
    """A guest can adjust only their own mix and switch microphones without leaving the room."""
    output = listener.root / "radio.f32"

    def level():
        start = output.stat().st_size
        speaker.key("k", .85)
        time.sleep(.4)
        # Exclude encoder attack and release. Use a sustained interval, not a single peak.
        loud = sorted(measure(output, start, TONES[speaker.name]))[-18:]
        assert len(loud) == 18
        return sum(loud) / len(loud)

    press(listener, "Down", "Return", "Down", "Return")  # Manage Squad, host.
    full = level()
    press(listener, *(["Left"] * 5))
    half = level()
    press(listener, "Down", "Return")
    muted = level()
    press(listener, "Return")
    restored = level()
    print(f"Guest mix 100%, 50%, mute, restored: {full:.3f} {half:.3f} {muted:.3f} {restored:.3f}", flush=True)
    assert full > .065 and muted < .02 and .42 < half / full < .58 and .42 < restored / full < .58
    press(listener, "Up", "Return")  # Reset gain for the mission.
    press(listener, "Escape", "Down", "Return", "Down", "Right")  # Choose the actual SDL disk source.
    page = settings_path(listener)
    device = radio_rows(listener, page)["INPUT DEVICE"]["value"]
    assert device and device not in ("SYSTEM DEFAULT", "DISCONNECTED"), device
    menu_voice(listener, speaker, "explicit microphone")
    press(listener, "Left", "Escape", "Escape")  # Return to system default.
    assert radio_rows(listener, page)["INPUT DEVICE"]["value"] == "SYSTEM DEFAULT"


def radio(party, ready, scenario):
    """Use the real binding and default audio backend, including while a menu owns input."""
    party.audio = {"radio-activation": activity_input, "radio-room": impulse_input}.get(scenario, synthetic)
    if scenario == "dedicated-radio":
        server = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic", "level": 3, "difficulty": 1})
        server.logged("multiplayer: dedicated 127.")
        first = party.add("One")
        server.logged("multiplayer: dedicated mission 3 difficulty 1", 40)
        first.join()
        assert not (server.root / "radio.f32").exists()
    else:
        first = party.add("One", host=True)
        if scenario in ("radio", "radio-activation"):
            first.boot()
        else:
            first.enter(3)
        server = first
    second = party.add("Two")
    if scenario in ("radio", "radio-activation"):
        second.boot()
        first.wait(lambda: first.probe("lobby")["members"] == 3, "connect before entering a mission", 15)
        time.sleep(.7)
        if scenario == "radio-activation":
            menu_activity(first, second, "lobby")
        else:
            menu_voice(first, second, "lobby")
            menu_voice(second, first, "lobby")
            menu_levels(first, second)
        first.enter(3)
    second.join()
    ready(first, second)
    assert server.call("enemy", action="freeze_all", enabled=True)["ok"]
    if scenario == "radio-spectator":
        third = party.add("Three")
        third.join()
        ready(first, third)
        spectate(first, second, third)
        return
    if scenario == "radio-room":
        reflections(first, second)
        return
    if scenario == "radio-activation":
        activity(first, second)
        pause_game(first)
        second.wait(lambda: second.probe()["paused"], "receive the host pause", 8)
        second.key("Escape")
        menu_activity(first, second, "guest pause menu")
        return
    transmit(second, first)
    transmit(first, second)
    second.key("i")
    time.sleep(.45)
    menu_voice(second, first, "inventory")
    second.key("Escape")
    time.sleep(.35)
    if scenario == "radio":
        from chat import compose, editor
        compose(second, "")
        menu_voice(second, first, "text input", transmit=False)
        second.key("Escape")
        editor(second, False)
        pause_game(first)
        second.wait(lambda: second.probe()["paused"], "receive the host pause", 8)
        menu_voice(second, first, "host lock")
        menu_voice(first, second, "pause menu")
        first.key("Escape")
        second.wait(lambda: not second.probe()["paused"], "resume", 8)
        menu_voice(second, first, "resumed")
