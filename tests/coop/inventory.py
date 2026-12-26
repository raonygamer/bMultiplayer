"""Check native pickups and the inventory overlay on live campaign instances."""

import math
import time

from combat import enemies
from lobby import press
from travel import activate, enter, settled, wait_at_door


def contents(client):
    return client.probe("inventory")


def drops(client):
    return [item for item in contents(client)["items"] if not item["key"]]


def drop_of(client, kind):
    return next((item for item in drops(client) if item["kind"] == kind), None)


def landed(host, guest, kind):
    """Compare the host's physical result against the guest's rendered axes and contact point."""
    last = None
    still = 0

    def matching():
        nonlocal last, still
        a, b = drop_of(host, kind), drop_of(guest, kind)
        if not a or not b:
            return False
        fields = ("position", "up", "forward")
        settled = last and all(math.dist(last[key][:3], a[key][:3]) < .002 for key in fields)
        last = a
        still = still + 1 if settled else 0
        if still >= 3 and all(math.dist(a[key][:3], b[key][:3]) < .007 for key in fields):
            assert not b["dynamic"], b
            return a
        return False

    return host.wait(matching, "settle the drop in the same position and orientation", 9)


def take(client, position):
    """Use the native interaction after entering reach and raising the current gun."""
    client.move(position[:3])
    time.sleep(.7)
    client.key("f", .78)


def give(client, index):
    press(client, "i", *(["Right"] * index), "Return")
    time.sleep(.55)
    press(client, "Escape")


def throwing(host, guest, link):
    """Follow the guest's quick drop through contact and recovery on a lossy link."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest.look(-math.pi * .5, 0)
    time.sleep(.5)
    start = guest.probe()["position"][:3]
    carried = contents(guest)["slots"]
    guest.key("b", .1)
    first = host.wait(lambda: drop_of(host, 2), "see the guest release a weapon", 6)
    assert first["dynamic"] and first["position"][1] > start[1] + .45, (first, start)
    last = landed(host, guest, 2)
    assert math.dist(first["position"][:3], last["position"][:3]) > .4
    assert math.dist(first["up"], last["up"]) > .1
    assert last["position"][0] < start[0] and abs(last["position"][1] - start[1]) < .32
    assert len(drops(host)) == len(drops(guest)) == 1
    assert sum(slot[0] >= 0 for slot in contents(guest)["slots"]) == 1
    take(guest, last["position"])
    guest.wait(lambda: contents(guest)["slots"] == carried and not drops(host)
               and not drops(guest), "recover one weapon and its original magazine", 8)
    assert link.dropped and link.duplicates
    print(f"Guest weapon settled and was retrieved with {link.dropped} lost and {link.duplicates} duplicate packets")


def readmission(host, guest, link):
    """The same title world must receive a fresh item list without keeping stale replicas."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    carried = contents(guest)["slots"]
    guest.key("b", .1)
    gun = landed(host, guest, 2)
    loads = guest.lines().count("multiplayer: joining level ")
    restores = guest.lines().count("multiplayer: restored ")
    link.block = "down"
    guest.wait(lambda: not guest.probe()["members"], "lose the old connection", 19)
    link.block = None
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") > restores and settled(guest, 1),
               "rejoin without reloading the mission", 15)
    guest.wait(lambda: drop_of(guest, 2), "receive the weapon again", 8)
    assert guest.lines().count("multiplayer: joining level ") == loads
    assert len(drops(guest)) == len(drops(host)) == 1
    take(guest, gun["position"])
    guest.wait(lambda: contents(guest)["slots"] == carried and not drops(guest) and not drops(host),
               "remove the only copy from both worlds", 7)
    print("The guest recovered one original magazine across a session timeout", flush=True)


def retained(party, host, guest, ready):
    """A weapon can outlive the unit where its owner let go of it."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    activate(guest, host, 1)
    wait_at_door(guest, host, 1)
    carried = contents(guest)["slots"]
    guest.key("b", .1)
    gun = landed(host, guest, 2)
    enter(host, 2, 2)
    for client in (host, guest):
        client.wait(lambda: settled(client, 2), "cross with the dropped gun still in reach", 15)
    late = party.add("Late")
    late.join()
    ready(host, late)
    players = host, guest, late
    for client in players:
        client.wait(lambda: settled(client, 2) and drop_of(client, 2), "restore the gun in unit two", 8)
        assert len(drops(client)) == 1
        copy = drop_of(client, 2)
        assert copy["rounds"] == gun["rounds"] and copy["variant"] == gun["variant"]
        assert math.dist(copy["position"][:3], gun["position"][:3]) < .05
    take(guest, gun["position"])
    guest.wait(lambda: contents(guest)["slots"] == carried and not any(drops(c) for c in players),
               "recover the retained weapon for exactly one participant", 8)
    print("A late joiner saw the original weapon in unit two and the guest recovered its magazine once", flush=True)


def matching_drops(host, *guests):
    """Match each pickup once, including duplicate boxes of the same kind."""
    expected = drops(host)
    for client in guests:
        remaining = drops(client)
        if len(remaining) != len(expected):
            return False
        for item in expected:
            for copy in remaining:
                if (not copy["dynamic"] and all(item[k] == copy[k] for k in ("kind", "variant", "rounds"))
                        and math.dist(item["position"][:3], copy["position"][:3]) < .07):
                    remaining.remove(copy)
                    break
            else:
                return False
    return True


def enemy_loot(party, host, guest, ready):
    """Force a native enemy drop to reuse occupied slots while the host stays at spawn."""
    guest.wait(lambda: len(enemies(host)) >= 3 and enemies(host).keys() == enemies(guest).keys(),
               "synchronize the street patrol", 15)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    start = host.probe()["position"][:3]
    origin = guest.probe()["position"][:3]
    # A clear patch of the lower street, between the parked cars.
    point = [-75.13, -3.59, 29.75]
    patrol = enemies(host)
    target = min(patrol, key=lambda k: math.dist(patrol[k]["position"][:3], point))
    assert host.call("enemy", action="move", slot=patrol[target]["slot"], position=point, heading=math.pi)["ok"]
    guest.move([point[0], point[1], point[2] - 3.7])
    guest.wait(lambda: target in enemies(guest) and math.dist(enemies(guest)[target]["position"][:3], point) < .2,
               "receive the distant target", 5)
    assert math.dist(guest.probe()["position"][:3], start) > 65
    time.sleep(1)
    pool = contents(host)
    for index in range(pool["capacity"] - pool["occupied"]):
        position = [start[0] - .35 * index, start[1] + .1, start[2] + 4.8]
        assert host.call("experiment", action="pickup", kind=1, variant=3, position=position)["ok"]
    guest.wait(lambda: contents(guest)["occupied"] == pool["capacity"] and matching_drops(host, guest),
               "fill both pickup pools", 9)
    frames = {item["index"]: item["spawn_frame"] for item in contents(host)["items"]}
    assert len(frames) == pool["capacity"]
    kills = guest.probe()["kills"]
    for _ in range(5):
        if target not in enemies(host):
            break
        eye = guest.call("mission")["camera"]["position"]
        dx, dy, dz = (point[i] - eye[i] for i in range(3))
        guest.look(math.atan2(dx, dz), math.atan2(dy + 1.2, math.hypot(dx, dz)))
        guest.key("Mouse1", .32)
        time.sleep(.25)
    guest.wait(lambda: guest.probe()["kills"] == kills + 1 and target not in enemies(host),
               "kill one distant enemy with guest bullets", 5)
    guest.move(origin)

    def replacements():
        return [item for item in drops(host) if frames[item["index"]] != item["spawn_frame"]]

    host.wait(lambda: any(item["kind"] == 2 for item in replacements()), "recycle a slot for a rifle", 6)
    guest.wait(lambda: matching_drops(host, guest), "restore every replacement under packet loss", 9)
    late = party.add("Late")
    late.join()
    ready(host, late)
    guest.move(point)
    time.sleep(1)
    guest.wait(lambda: matching_drops(host, guest, late), "revisit the same drops after late join", 9)
    assert any(item["kind"] == 2 and math.dist(item["position"][:3], point) < 6 for item in replacements())
    print(f"All three players matched {len(drops(host))} drops, recycled slots {len(replacements())}", flush=True)


def inventory(party, host, guest, ready):
    """Exercise partial stacks, weapon exchanges, contested kit ownership and late join."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    origin = host.probe()["position"][:3]
    guest_start = guest.probe()["position"][:3]
    starting = contents(guest)
    weapons = [entry for entry in starting["slots"] if entry[0] >= 0]
    assert len(weapons) == 2 and not drops(host) and not drops(guest)
    assert not contents(host)["packs"] and not starting["packs"]
    # Naszran Foundry starts both players ten rounds under the pistol reserve limit.
    before = contents(host)["ammo"][0] + starting["ammo"][0]
    give(host, 2)
    pack = landed(host, guest, 1)
    assert contents(host)["ammo"][0] < before - starting["ammo"][0]
    guest.move(pack["position"][:3])
    guest.wait(lambda: contents(guest)["ammo"][0] > starting["ammo"][0], "accept rounds", 5)
    guest.move(guest_start)
    assert drop_of(guest, 1) and drop_of(host, 1)
    host.move(pack["position"][:3])
    host.wait(lambda: not drops(host) and not drops(guest), "take the remaining rounds", 6)
    assert contents(host)["ammo"][0] + contents(guest)["ammo"][0] == before
    print("Partial ammunition transfer conserved", before, "rounds")

    guest.key("b")
    gun = host.wait(lambda: drop_of(host, 2), "see the guest's gun", 7)
    assert gun["rounds"] == starting["slots"][starting["active"]][1]
    first = gun["position"][:3]
    gun = landed(host, guest, 2)
    print("Guest drop", first, "to", gun["position"][:3], flush=True)
    assert sum(w[0] >= 0 for w in contents(guest)["slots"]) == 1
    take(guest, gun["position"])
    guest.wait(lambda: contents(guest)["slots"] == starting["slots"] and not drops(host)
               and not drops(guest) and not contents(guest)["busy"], "take back the weapon", 7)
    print("A guest recovered the original magazine after a quick drop")

    kit = next(item for item in contents(host)["items"] if item["kind"] == 0 and item["variant"] == 0)
    for client in (guest, host):
        client.move(kit["position"][:3])
    host.wait(lambda: all(not any(item["key"] == kit["key"] for item in contents(c)["items"])
                          for c in (host, guest)), "remove the contested mission pickup", 7)
    assert contents(host)["packs"] + contents(guest)["packs"] == 1
    donor = host if contents(host)["packs"] else guest
    guest.move(guest_start)
    host.move(origin)
    # Drop away from the regroup point so the new player cannot take it during spawn.
    donor.move(kit["position"][:3])
    time.sleep(.6)
    give(donor, 2)
    dropped = landed(host, guest, 0)
    point = dropped["position"][:3]
    donor.move(origin if donor is host else guest_start)
    assert not contents(donor)["packs"]
    assert math.dist(point, origin) > 5
    late = party.add("Late")
    late.join()
    ready(host, late)
    assert not any(item["key"] == kit["key"] for item in contents(late)["items"])
    for key in ("position", "up", "forward"):
        assert math.dist(drop_of(late, 0)[key][:3], dropped[key][:3]) < .01
    late.move(point)
    clients = (host, guest, late)
    late.wait(lambda: all(not drops(c) for c in clients), "remove the kit for all players", 7)
    assert [contents(c)["packs"] for c in clients] == [0, 0, 1]
    print("Only the late joiner holds the traded kit after the contested pickup")
