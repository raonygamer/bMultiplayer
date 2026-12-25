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
    guest = party.add("Guest", rules={"enemy_health": .5, "friendly_fire": False})
    guest.join()
    ready(host, guest)

    def check(unit):
        current = host.probe("rules")
        assert current == guest.probe("rules") and options.items() <= current.items(), (unit, current)
        for client in (host, guest):
            assert client.probe("actors")["free"] <= 16

    check(1)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]

    def matched():
        original, replica = enemies(host), enemies(guest)
        if len(original) != 12 or original.keys() != replica.keys():
            return False
        return all(original[key]["health"] == replica[key]["health"] == 175 for key in original)

    guest.wait(matched, "match all six patrol pairs at 175 HP", 10)
    print("Twelve independent enemies with matching identities and health", flush=True)
    duel(host, guest)
    duel(guest, host)
    travel(host, guest, 3, check)
    for client in (host, guest):
        assert "world queue rejected" not in client.lines()
    print("Host rules preserved through each unit", flush=True)
