"""Check native pickups and the inventory overlay on live campaign instances."""

import math
import time

from lobby import press


def contents(client):
    return client.probe("inventory")


def drops(client):
    return [item for item in contents(client)["items"] if not item["key"]]


def drop_of(client, kind):
    return next((item for item in drops(client) if item["kind"] == kind), None)


def take(client, position):
    """Use the native interaction after entering reach and raising the current gun."""
    client.move(position[:3])
    time.sleep(.7)
    client.key("f", .78)


def give(client, index):
    press(client, "i", *(["Right"] * index), "Return")
    time.sleep(.55)
    press(client, "Escape")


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
    pack = guest.wait(lambda: drop_of(guest, 1), "see the host's ammunition", 6)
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
    assert math.dist(gun["position"], drop_of(guest, 2)["position"]) < .01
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
    point = host.wait(lambda: drop_of(host, 0), "receive the kit drop", 6)["position"][:3]
    donor.move(origin if donor is host else guest_start)
    assert not contents(donor)["packs"]
    assert math.dist(point, origin) > 5
    late = party.add("Late")
    late.join()
    ready(host, late)
    assert not any(item["key"] == kit["key"] for item in contents(late)["items"])
    assert math.dist(drop_of(late, 0)["position"][:3], point) < .01
    late.move(point)
    clients = (host, guest, late)
    late.wait(lambda: all(not drops(c) for c in clients), "remove the kit for all players", 7)
    assert [contents(c)["packs"] for c in clients] == [0, 0, 1]
    print("Only the late joiner holds the traded kit after the contested pickup")
