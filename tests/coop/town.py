"""Exercise real server physics and destruction as Naszran Town streams its last units."""

import math
import time

from combat import enemies, equip
from inventory import contents, drops, landed, take
from travel import centre, travel, triggers


def gunner(host, guest, area, target):
    """Let the mission spawn the RPG soldier, then kill it with native damage."""
    host.move(centre(triggers(host, True)[area]))
    for client in (host, guest):
        client.wait(lambda: enemies(client).get(target, {}).get("held") == "BG1_RPG",
                    f"see RPG soldier {target:X}", 6)
    for _ in range(5):
        if target not in enemies(host):
            break
        host.probe("strike", target=target)
        time.sleep(.23)
    guest.wait(lambda: target not in enemies(host) and target not in enemies(guest),
               "retire the RPG soldier on both machines", 5)
    print(f"Town RPG soldier {target:X} killed on both machines", flush=True)


def return_through_floor(host, guest):
    """Only an actual descent should unlock the return climb on the server."""
    slot = guest.probe()["slot"]

    def body():
        return host.probe("locomotion", slot=slot)

    guest.move([3.25, 6.65, 150.6], math.pi)
    guest.look(math.pi, .67)
    guest.wait(lambda: abs(body()["position"][1] - 6.45) < .1, "stand above the opening", 4)
    before = body()
    with guest.holding("s"):
        guest.wait(lambda: body()["position"][1] < 3.55, "descend through the opening", 4)
    guest.wait(lambda: abs(body()["position"][1] - 3.43) < .08, "settle below the opening", 3)
    with guest.holding("w"):
        guest.wait(lambda: body()["position"][1] > 6.35 and body()["position"][2] < 152.5,
                   "climb back through the opening", 5)
    guest.wait(lambda: math.dist(body()["position"], guest.probe()["position"][:3]) < .15,
               "agree on the upper floor", 3)
    after = body()
    assert after["placement"] == before["placement"] and not after["down"], after
    assert abs(after["position"][1] - 6.45) < .12, after
    print("Town guest climbed back through the unit 3 opening without a placement", flush=True)


def descend(host, guest):
    """Walk through the opening using game input. No new placement may carry us down."""
    guest.move([-23.925, 12.286, 252.248], 0.)
    guest.look(0., -.24)
    slot = guest.probe()["slot"]

    def body():
        return host.probe("locomotion", slot=slot)

    guest.wait(lambda: abs(body()["position"][1] - 12.156) < .06, "stand on the upper floor", 4)
    before = body()
    assert before["layer"] == before["local_layer"], before
    with guest.holding("w"):
        guest.wait(lambda: body()["position"][1] < 9.4, "walk off the ledge", 4)
    guest.wait(lambda: abs(body()["position"][1] - 9.156) < .08, "land on the lower floor", 3)
    time.sleep(.6)
    after = body()
    assert after["placement"] == before["placement"] and not after["down"], after
    assert abs(after["position"][1] - 9.156) < .08, after
    assert math.dist(after["position"], guest.probe()["position"][:3]) < .15, after
    print("Town guest walked through the opening and stayed on the lower floor", flush=True)


def town(host, guest):
    """Cross the streaming doors in order so old registrations get reused."""
    def visit(unit):
        if unit == 3:
            return_through_floor(host, guest)
        if unit == 5:
            gunner(host, guest, 0x72AE391BE2C7BF25, 0x72AE391BE2C7B2A7)
            descend(host, guest)

    travel(host, guest, 5, visit)
    gunner(host, guest, 0x72AE391DCB0FE430, 0x72AE391DCB0FC3FD)
    gunner(host, guest, 0x72AE391DCB0FD0A7, 0x72AE391DCB0FC401)


def town_pickups(host, guest):
    """A shared kit leaves room for a weapon on only one machine."""
    old = set()

    def remember(unit):
        if unit == 1:
            old.update(i["key"] for i in contents(guest)["items"] if i["flags"] == 4 and i["key"])

    travel(host, guest, 5, remember)
    host.wait(lambda: all(contents(c)["occupied"] == 64 for c in (host, guest)), "fill both pickup pools", 4)
    original = {i["key"] for i in contents(guest)["items"]}
    kits = [i for i in contents(host)["items"] if i["kind"] == 0 and i["variant"] == 0]
    kit = max(kits, key=lambda i: i["position"][2])
    host.move(kit["position"][:3])
    host.wait(lambda: contents(host)["occupied"] == 63, "use only the host's kit", 3)
    assert contents(guest)["occupied"] == 64

    x, y, z = centre(triggers(host, True)[0x72AE391DCB0FD0A7])
    host.move([x, y, z], 0.)
    guest.move([x - 2, y + .1, z + 2], math.pi / 2)
    equip(host, "BG1_AK1", 47)
    time.sleep(3)
    host.key("b", .1)

    def rifles(client):
        return [i for i in drops(client) if i["kind"] == 2 and i["variant"] == 5 and i["rounds"] == 47]

    guest.wait(lambda: len(rifles(host)) == len(rifles(guest)) == 1, "make room for the same AK", 5)
    remaining = {i["key"] for i in contents(guest)["items"]}
    assert kit["key"] in remaining and len(original - remaining) == 1 and original - remaining <= old
    take(guest, landed(host, guest, 2)["position"])
    guest.wait(lambda: [5, 47] in contents(guest)["slots"] and not rifles(host) and not rifles(guest),
               "transfer the rifle and all 47 rounds exactly once", 5)
    print("Town guest collected the AK from a full pickup pool and kept the shared kit.", flush=True)
