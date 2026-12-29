"""Exercise the live combat rules and the room that owns them."""

import math
import time

from combat import enemies, isolate_shooter
from travel import travel


def duel(shooter, target):
    """Fire a real trigger then route a close strike to the same participant."""
    slot = target.probe()["slot"]
    a = shooter.probe()["position"]
    b = target.probe()["position"]
    dx, dz = b[0] - a[0], b[2] - a[2]
    assert .75 < math.dist(a[:3], b[:3]) < 2.4
    shooter.look(math.atan2(dx, dz), math.atan2(b[1] - a[1] - .35, math.hypot(dx, dz)))
    key = next(actor["key"] for actor in shooter.probe("actors")["actors"] if actor["partner"] == slot)
    assert target.call("player", action="invulnerable", enabled=False)["ok"]
    health = target.probe()["health"]
    rounds = shooter.probe()["rounds"]
    shooter.key("Mouse1", .32)
    shooter.wait(lambda: shooter.probe()["rounds"] < rounds, "release the trigger over a partner", 3)
    target.wait(lambda: target.probe()["health"] < health, "receive a partner's bullet", 3)
    time.sleep(.65)
    after = target.probe()["health"]
    shooter.look(math.atan2(dx, dz), math.atan2(b[1] - a[1] - .35, math.hypot(dx, dz)))
    swing = shooter.probe("strike", target=key) if shooter.host else shooter.probe("swing")
    assert swing.get("swing") or swing.get("struck") == key
    target.wait(lambda: target.probe()["health"] < after, "apply a partner's melee hit", 3)
    time.sleep(.5)
    assert after - target.probe()["health"] in (50, 100), "strike charged incorrectly"
    print(f"{shooter.name} fired and struck, {target.name} health {health} -> {after} -> {target.probe()['health']}", flush=True)
    assert target.call("player", action="invulnerable", enabled=True)["ok"]


def server_rules(party, ready):
    """A guest's own host options cannot change the current room."""
    options = {"enemy_count": 2, "enemy_damage": 1.5, "enemy_health": 1.75, "friendly_fire": True}
    host = party.add("Host", host=True, rules=options)
    host.enter(3)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest = party.add("Guest", rules={"enemy_health": .5, "friendly_fire": False})
    guest.join()
    ready(host, guest)

    def check(unit):
        current = host.probe("rules")
        assert current == guest.probe("rules") and options.items() <= current.items(), (unit, current)
        for client in (host, guest):
            assert client.probe("actors")["free"] <= 16

    check(1)

    def matched(extra):
        original, replica = enemies(host), enemies(guest)
        if len(original) != 6 or original.keys() != replica.keys():
            return
        if all(original[k]["health"] == replica[k]["health"] == 175
               and original[k].get("reinforcement", False) == replica[k].get("reinforcement", False) == extra
               and math.dist(original[k]["position"][:3], replica[k]["position"][:3]) < .15 for k in original):
            return original

    first = guest.wait(lambda: matched(True), "match the six soldiers in the first wave at 175 HP", 10)
    duel(host, guest)
    duel(guest, host)
    home = guest.probe()["position"][:3]
    for index, key in enumerate(first):
        if index == len(first) - 1:
            guest.move(home)
            time.sleep(3)
            assert set(enemies(host)) == set(enemies(guest)) == {key}, "refilled a partially cleared wave"
        for attempt in range(10):
            victim = enemies(host).get(key)
            if not victim:
                break
            # Keep the fixture out of corners and clear of the other bodies.
            # A guest cannot choose which soldier a swing will hit.
            x, y, z = guest.probe()["position"][:3]
            assert host.call("enemy", action="move", slot=victim["slot"],
                             position=[x, y, z + .89], heading=math.pi)["ok"]
            if attempt == 0:
                guest.look(0, -.25)
            time.sleep(.18)
            if key in enemies(guest) and host.probe("locomotion", slot=1, target=key).get("exposed"):
                assert guest.probe("swing")["swing"]
            time.sleep(.45)
        guest.wait(lambda: key not in enemies(host) and key not in enemies(guest), f"clear wave member {key:x}", 3)
    guest.move(home)
    assert not enemies(host) and not enemies(guest)
    second = guest.wait(lambda: matched(False), "release the linked mission wave on both peers", 12)
    assert first.keys().isdisjoint(second)
    print("Two waves of six, matching positions and 175 HP, no refill until the last kill", flush=True)
    travel(host, guest, 3, check)
    for client in (host, guest):
        assert "world queue rejected" not in client.lines()
    print("Host rules preserved through each unit", flush=True)


def falling_objects(party, ready):
    """Send the same prop contact to the predicted character and its server body."""
    host = party.add("Host", host=True)
    host.enter(3)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest = party.add("Guest")
    guest.join()
    ready(host, guest)
    slot = guest.probe("lobby")["slot"]
    start = guest.probe()["health"]

    def hit(peer, kind):
        # Foundry unit 1. Prop 0 is below the volume threshold, prop 3
        # is large enough to hurt, and prop 92 can crush at high speed.
        prop = {"small": 0, "crush": 92}.get(kind, 3)
        contact = peer.probe("impact", kind=kind, slot=slot if peer.host else 0, prop=prop)
        assert "prop" in contact, (peer.name, kind, contact)
        print(peer.name, kind, contact, flush=True)

    assert guest.call("player", action="invulnerable", enabled=False)["ok"]
    hit(guest, "direct")
    hit(guest, "crush")
    hit(host, "small")
    hit(host, "weak")
    hit(host, "away")
    time.sleep(.75)
    assert guest.probe()["health"] == start
    assert guest.call("player", action="invulnerable", enabled=True)["ok"]
    hit(host, "direct")
    guest.wait(lambda: guest.probe()["health"] == start - 50, "charge a moving prop once", 4)
    hit(host, "crush")
    host.wait(lambda: host.probe("locomotion", slot=slot)["down"], "confirm a lethal falling object", 4)
    guest.wait(lambda: not guest.probe()["control"], "enter recovery after the server hit", 4)
    print("Local contacts ignored, 50 HP for one direct hit, falling object downed the guest", flush=True)


def player_hits(party, ready):
    """Exercise the title's live round, blank, player capsule and team rules on both seats."""
    host = party.add("Host", host=True, rules={"enemy_damage": 4})
    host.enter(0, difficulty=3)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest = party.add("Guest")
    guest.join()
    ready(host, guest)
    pair = (host, guest)
    spawn = [client.probe()["position"][:3] for client in pair]
    patrol = next(actor for actor in enemies(host).values() if actor["weapon"] == 5)
    isolate_shooter(host, host.probe("actors", targets=True), patrol["key"], spawn[0])
    assert host.call("enemy", action="move", slot=patrol["slot"],
                     position=[-82.12, -3.699, 34.6], heading=1.57)["ok"]
    for client in pair:
        assert client.call("player", action="invulnerable", enabled=False)["ok"]

    def health():
        return [client.probe()["health"] for client in pair]

    for seat in (1, 0):
        victim = pair[seat]
        pair[1 - seat].move(spawn[1 - seat])
        victim.move([-72.4, -3.698, 33.92])
        time.sleep(.6)
        for live, edge, yaw in ((False, 0, 0), (True, .72, 0), (True, .35, 0),
                                (True, -.35, math.pi), (True, 0, -1.5), (True, 0, 1.64)):
            victim.look(yaw, 0)
            time.sleep(.37)
            expected = health()
            shot = host.probe("enemy-shot", target=patrol["key"], slot=victim.probe()["slot"],
                              offset=edge, live=live)
            assert shot["fired"] and shot["weapon"] == 5, shot
            if live and abs(edge) < .5:
                expected[seat] -= 4 * 26
                victim.wait(lambda: health() == expected, f"confirm one hit on {victim.name}", 3)
            time.sleep(.42)
            assert health() == expected, (victim.name, live, edge, expected, health())
        print(f"{victim.name} took four 104 HP hits, no blank, miss or duplicate", flush=True)


def wounds(party, ready):
    """Confirm a server hit through local invulnerability, then consume a genuine kit exactly once."""
    from inventory import collect_kit

    host = party.add("Host", host=True, rules={"friendly_fire": True})
    host.enter(3)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest = party.add("Guest")
    guest.join()
    ready(host, guest)
    maximum = guest.probe()["health"]
    collect_kit(host, guest)
    time.sleep(.9)

    def shoot():
        a = host.probe()["position"]
        b = guest.probe()["position"]
        dx, dz = b[0] - a[0], b[2] - a[2]
        host.look(math.atan2(dx, dz), math.atan2(b[1] - a[1] - .35, math.hypot(dx, dz)))
        # A local debug flag cannot veto the simulation's hit.
        assert guest.call("player", action="invulnerable", enabled=True)["ok"]
        host.key("Mouse1", .32)
        guest.wait(lambda: guest.probe()["health"] < maximum, "receive server damage", 4)
        time.sleep(.5)
        return guest.probe()["health"]

    first = shoot()
    assert guest.probe("use_pack")["health_packs"] == 0
    time.sleep(.6)
    assert guest.probe()["health"] == maximum
    second = shoot()
    assert guest.probe("health_pack")["health_packs"] == 1
    assert guest.probe("use_pack")["health"] == maximum
    guest.wait(lambda: guest.probe()["health"] == second, "reject a locally manufactured kit", 3)
    print(f"Server hit a locally protected guest twice ({first}, {second}). Only the acquired kit healed.", flush=True)

    # Keep the local protection active for a server strike and two simultaneous shock waves.
    key = next(a["key"] for a in host.probe("actors")["actors"] if a["partner"] == 1)
    assert host.probe("strike", target=key)["struck"] == key
    guest.wait(lambda: guest.probe()["health"] < second, "receive the server strike", 3)
    time.sleep(.5)
    remaining = guest.probe()["health"]
    assert second - remaining in (50, 100)
    assert host.probe("shock", target=key)["queued"] == 125
    guest.wait(lambda: guest.probe()["health"] == remaining - 100, "receive the combined shock wave", 4)
    time.sleep(.5)
    assert guest.probe()["health"] == remaining - 100
    print("The server charged one melee hit and 100 HP for two simultaneous blast contributions", flush=True)


def dedicated_pair(party):
    """Start two guests with no physical host and wait for both replicas."""
    from link import body

    server = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic", "level": 3, "difficulty": 0, "friendly_fire": True})
    server.logged("multiplayer: dedicated 127.")
    first = party.add("One")
    first.join()
    first.wait(lambda: first.probe().get("control"), "take control", 35)
    assert server.call("enemy", action="freeze_all", enabled=True)["ok"]
    second = party.add("Two")
    second.join()
    second.wait(lambda: second.probe().get("control"), "take control", 35)
    for client, slots in ((server, (1, 2)), (first, (2,)), (second, (1,))):
        client.wait(lambda: all(body(client, slot) == 1 for slot in slots), "attach both guests", 10)
    assert server.probe()["members"] == 6 and not body(server, 0)
    return server, first, second


def dedicated_kits(party):
    """Treat two distinct wounds in reverse order. No seat may spend the other's kit."""
    from inventory import collect_kit
    from lobby import press

    server, first, second = dedicated_pair(party)
    effects = server.probe("kit-effects")["calls"]
    for player in (first, second):
        collect_kit(server, player)

    def kits(player):
        return server.probe("balance", slot=player.probe()["slot"])["packs"]

    for player, damage in ((first, 780), (second, 960)):
        assert player.probe()["health"] == 1200
        assert server.probe("hurt", slot=player.probe()["slot"], amount=damage)["ok"]
        player.wait(lambda: player.probe()["health"] == 1200 - damage, "receive a distinct wound", 5)
    for player, other in ((second, first), (first, second)):
        partner = other.probe()
        remaining = kits(other)
        expected = math.sqrt(player.probe()["health"] ** 2 + .5 * 1200 ** 2)
        press(player, "h")
        player.wait(lambda: not kits(player) and not player.probe()["health_packs"] and
                    abs(player.probe()["health"] - expected) < .001, "reconcile the patient's own kit", 6)
        assert kits(other) == remaining
        current = other.probe()
        assert all(current[key] == partner[key] for key in ("health", "health_packs"))
        assert server.probe("kit-effects")["calls"] == effects
        print(f"{player.name} healed to {expected:.3f} HP without changing {other.name}'s inventory or health", flush=True)


def dedicated_duel(party):
    """Deny a distant melee request. Then route real hits between two guests on a server without a player."""
    from link import body

    server, first, second = dedicated_pair(party)
    x, y, z = first.probe()["position"][:3]
    second.move([x + 5, y, z])
    time.sleep(1)
    assert math.dist(first.probe()["position"][:3], second.probe()["position"][:3]) > 3
    protected = second.probe()["health"]
    assert first.probe("swing")["swing"]
    time.sleep(.7)
    assert second.probe()["health"] == protected
    second.move([x + 1.4, y, z])
    # Face each other. At this distance a side-on torso can clear BLACK's muzzle ray.
    second.look(-math.pi / 2)
    time.sleep(1)
    duel(first, second)
    duel(second, first)
    assert server.probe()["members"] == 6 and not body(server, 0)
