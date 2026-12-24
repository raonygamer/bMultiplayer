"""Validate the real projectile pools and host decisions on live mission characters."""

from concurrent.futures import ThreadPoolExecutor
import math
import time


def launch(shooter, observers, weapon=None):
    """Compare a single native launch against its replays, including forwarding through the host."""
    if weapon:
        assert shooter.call("player", action="weapon", weapon=weapon, rounds=1).get("ok")
        time.sleep(3)  # The native equip animation owns the fire control.
    rocket = weapon == "BG1_RPG"
    clients = (shooter, *observers)
    for client in clients:
        client.wait(lambda: not client.probe().get("projectiles"), "retire the previous launch", 8)
    seen = {}
    with ThreadPoolExecutor(max_workers=1) as pool:
        key = pool.submit(shooter.key, "Mouse1" if weapon else "g", .34)
        deadline = time.monotonic() + 3
        while len(seen) != len(clients) and time.monotonic() < deadline:
            for client in clients:
                if client in seen:
                    continue
                shots = client.probe().get("projectiles", [])
                if not shots:
                    continue
                assert len(shots) == 1, (client.name, shots)
                shot = shots[0]
                assert shot["rocket"] == rocket
                assert shot["side"] == (3 if client is shooter else 1)
                if rocket:
                    assert not shot["ai"] and not shot["flag"]
                seen[client] = shot
        key.result()
    assert len(seen) == len(clients), [c.name for c in clients if c not in seen]
    reference = seen[shooter]
    for observer in observers:
        # Polls can see consecutive physics ticks. Horizontal speed does not change in flight.
        shot = seen[observer]
        assert math.dist(shot["velocity"][:3:2], reference["velocity"][:3:2]) < .1
        assert math.dist(shot["position"][:3], reference["position"][:3]) < 6
    if weapon:
        assert shooter.probe()["rounds"] == 0
    print(f"{shooter.name} fired {weapon or 'hand grenade'} on {len(clients)} instances", flush=True)


def enemies(client):
    """List living mission enemies by script identity instead of local character pool index."""
    return {a["key"]: a for a in client.probe("actors")["actors"]
            if a["partner"] == 15 and a["type"] >= 36 and not a["state"] and a["health"] > 0}


def strikes(host, guest):
    """Check both enemy dictionaries in Veblensk and apply a melee strike through the guest."""
    def matched():
        primary = enemies(host)
        replica = enemies(guest)
        if not primary or primary.keys() != replica.keys():
            return False
        if not {36, 37} <= {a["type"] for a in primary.values()}:
            return False
        return primary

    actors = guest.wait(matched, "match the host's enemies from both model dictionaries", 15)
    target = max(actors, key=lambda k: (actors[k]["health"], -actors[k]["position"][0]))
    assert math.dist(guest.probe()["position"][:3], actors[target]["position"][:3]) > 10
    assert guest.probe("strike", target=target)["struck"] == target
    time.sleep(.4)
    assert enemies(host)[target]["health"] == actors[target]["health"]
    print(f"Matched {len(actors)} enemies and rejected distant melee", flush=True)
    for _ in range(4):
        victim = enemies(host).get(target)
        if not victim:
            break
        x, y, z = victim["position"][:3]
        guest.move([x, y, z - 1])
        time.sleep(.23)
        assert guest.probe("strike", target=target)["struck"] == target
        time.sleep(.45)
    guest.wait(lambda: target not in enemies(host) and target not in enemies(guest),
               "remove the melee victim on both peers", 3)
    assert host.probe()["control"] and guest.probe()["control"]
    print("Host accepted a nearby strike and replicated the death", flush=True)
