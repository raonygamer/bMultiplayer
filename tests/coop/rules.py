"""Exercise the live combat rules and the room that owns them."""

import math
import time

from combat import enemies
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
    assert shooter.probe("strike", target=key)["struck"] == key
    target.wait(lambda: target.probe()["health"] < after, "apply a partner's melee hit", 3)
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
        for _ in range(5):
            victim = enemies(host).get(key)
            if not victim:
                break
            x, y, z = victim["position"][:3]
            guest.move([x, y, z - .9])
            time.sleep(.3)
            if key in enemies(guest):
                assert guest.probe("strike", target=key)["struck"] == key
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
