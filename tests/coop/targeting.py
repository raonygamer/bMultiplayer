"""Compare what the title's actual patrol sees, chooses and shoots at on the server."""

import math
import time

from combat import watch_shooter


def freeze(host, enabled):
    assert host.call("enemy", action="freeze_all", enabled=enabled)["ok"]


def engage(host, guest, home, first, second):
    """Place visible competitors without bringing a third ally back into the line of fire."""
    freeze(host, True)
    host.move(home)
    guest.move(second)
    host.move(first)
    time.sleep(.42)
    assert host.call("enemy", action="ignore", enabled=False)["ok"]
    freeze(host, False)


def observe(host, target, chosen, other, tied=False, absent=False):
    """Wait for a real shot with fresh, consistent target distances and scores."""
    previous = target()["rounds"]
    last = None

    def fired():
        nonlocal previous, last
        actor = target()
        shot = actor["rounds"] < previous
        previous = actor["rounds"]
        records = actor["targets"]
        visible = {identity: (score, distance) for identity, seen, score, distance in records if seen}
        selected = records[actor["selected"]][0] if actor["selected"] >= 0 else -1
        last = (records, selected, previous)
        if not shot or selected != chosen or chosen not in visible:
            return False
        if absent:
            return other not in visible
        if other not in visible:
            return False
        lead = visible[other][1] - visible[chosen][1]
        if not tied:
            return lead > 2.
        # A patrol values each metre at 100/30 points. Once both players
        # are visible only the incumbent's five-point preference remains.
        bias = visible[chosen][0] - visible[other][0] - lead * (100 / 30)
        if abs(lead) < .8 and abs(bias - 5.) < .18:
            return lead, bias
        return False

    try:
        return host.wait(fired, f"see a shot at target {chosen}", 8)
    except TimeoutError:
        print(f"Latest target list, selection and magazine {last}", flush=True)
        raise


def equal_range(host, guest):
    """Let each seat win on distance, then move the two players to equal range."""
    target, _, _, local, remote, home, _ = watch_shooter(host, guest)
    near = [-72.40, -3.698, 33.92]
    far = [-69.34, -3.698, 35.15]
    for player, incumbent, challenger in ((host, local, remote), (guest, remote, local)):
        engage(host, guest, home, *((near, far) if player is host else (far, near)))
        observe(host, target, incumbent, challenger)
        freeze(host, True)
        # Recompute the circle around the moving shooter. Do not force a
        # target, alter any scoring data or hide one player behind the other.
        eye = target()["position"][:3]
        radius = math.dist(eye, [-70.3, -3.698, 34.5])
        points = []
        for x in (-72.65, -69.75):
            depth = radius ** 2 - (x - eye[0]) ** 2 - (-3.698 - eye[1]) ** 2
            assert depth > 0, eye
            points.append([x, -3.698, eye[2] + math.sqrt(depth)])
        if player is guest:
            points.reverse()
        engage(host, guest, home, *points)
        lead, bias = observe(host, target, incumbent, challenger, tied=True)
        print(f"{player.name} retained focus at a {lead:+.2f} m difference with {bias:.2f} incumbent points", flush=True)


def replacement(party, host, guest, ready):
    """Leave under fire, occupy the same seat and fall while the same patrol is firing."""
    target, _, _, local, remote, home, _ = watch_shooter(host, guest)
    near = [-72.40, -3.698, 33.92]
    far = [-69.34, -3.698, 35.15]
    engage(host, guest, home, far, near)
    observe(host, target, remote, local)
    freeze(host, True)
    guest.close()
    host.wait(lambda: host.probe()["members"] == 1, "release the first operator", 20)
    freeze(host, False)
    observe(host, target, local, remote, absent=True)
    freeze(host, True)
    other = party.add("Replacement")
    other.join()
    ready(host, other)
    assert other.probe("lobby")["slot"] == 1
    roster = host.probe("actors", targets=True)["actors"]
    current = [a["target_id"] for a in roster if a["partner"] == 1]
    assert len(current) == 1 and current[0] >= 0 and current[0] != local
    engage(host, other, home, far, near)
    observe(host, target, current[0], local)
    assert host.probe("defeat", slot=1)["ok"]
    other.wait(lambda: other.probe()["state"] in (2, 3), "fall while selected", 5)
    observe(host, target, local, current[0], absent=True)
    print(f"Patrol left target {remote} on disconnect, engaged the new occupant {current[0]} and switched back when down", flush=True)


def fallen_focus(host, guest, host_falls):
    """Down a visible incumbent. Check every enemy's retained records, even outside its next sight scan."""
    target, _, _, local, remote, home, _ = watch_shooter(host, guest)
    near = [-72.40, -3.698, 33.92]
    far = [-69.34, -3.698, 35.15]
    fallen, survivor = (host, guest) if host_falls else (guest, host)
    old, living = (local, remote) if host_falls else (remote, local)
    engage(host, guest, home, *((near, far) if host_falls else (far, near)))
    observe(host, target, old, living)
    if host_falls:
        host.probe("down")
    else:
        assert host.probe("defeat", slot=1)["ok"]
    fallen.wait(lambda: fallen.probe()["state"] in (2, 3), "confirm the selected player's fall", 5)
    before = target()["rounds"]
    started = time.monotonic()
    misses = []
    shot = False
    samples = 0
    while time.monotonic() - started < 8:
        roster = host.probe("actors", targets=True)
        for actor in roster["actors"]:
            if actor.get("state") or actor.get("health", 0) <= 0 or actor.get("partner") != 15 or actor["type"] < 0x24:
                continue
            targets = actor.get("targets", ())
            if any(entry[0] == old for entry in targets):
                misses.append((actor["key"], actor["selected"], targets))
        current = target()
        index = current["selected"]
        if index >= 0 and current["targets"][index][0] == living and current["rounds"] < before:
            shot = True
        before = current["rounds"]
        samples += 1
        if shot and time.monotonic() - started >= 1.5:
            break
        time.sleep(.028)
    print(f"{fallen.name} down, {len(misses)} stale records in {samples} observations, shot at {survivor.name}={shot}", flush=True)
    assert not misses, (old, misses[:3])
    assert shot, target()

    # A rescue may allocate a fresh target ID for the guest. Never cache the pre-fall seat mapping.
    freeze(host, True)
    feet = fallen.probe()["position"][:3]
    survivor.move([feet[0] + 1.1, feet[1], feet[2]])
    survivor.key("f", 3.6)
    fallen.wait(lambda: fallen.probe()["control"], "get up after the rescue", 6)
    time.sleep(.65)
    roster = host.probe("actors", targets=True)
    revived = roster["local_target"] if host_falls else next(
        a["target_id"] for a in roster["actors"] if a["partner"] == 1)
    assert revived >= 0 and revived != living
    engage(host, guest, home, *((near, far) if host_falls else (far, near)))
    observe(host, target, revived, living)
    print(f"Patrol reacquired {fallen.name} after rescue", flush=True)
