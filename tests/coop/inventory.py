"""Check native pickups and the inventory overlay on live campaign instances."""

import math
import time

from combat import aim_at_torso, enemies, wait_for_target
from lobby import press
from travel import activate, enter, settled, wait_at_door


def contents(client):
    return client.probe("inventory")


def collect_kit(host, player):
    """Take one mission kit through BLACK and wait for the owner's server balance."""
    start = player.probe()
    count = start["health_packs"] + 1
    slot = player.probe("lobby")["slot"]
    kit = next(item for item in contents(host)["items"] if item["kind"] == 0 and item["variant"] == 0)
    player.move(kit["position"][:3])
    player.wait(lambda: player.probe()["health_packs"] == count, "take the mission kit", 6)
    host.wait(lambda: not any(item["key"] == kit["key"] for item in contents(host)["items"]),
              "retire the collected kit", 5)
    if player is not host:
        host.wait(lambda: host.probe("balance", slot=slot)["packs"] == count, "credit the guest's kit", 5)
    player.move(start["position"][:3])


def drops(client):
    return [item for item in contents(client)["items"] if not item["key"]]


def drop_of(client, kind):
    return next((item for item in drops(client) if item["kind"] == kind), None)


def approach_kit(host, client, point, variant=0):
    """Approach one test pickup. Return predicates for its two pool entries, independent of other loot."""
    def locate(observer):
        return next((item for item in drops(observer) if not item["kind"] and item["variant"] == variant
                     and math.dist(item["position"][:3], point) < .6), None)

    def tracked(observer, kit):
        return lambda: any(item["index"] == kit["index"] and item["spawn_frame"] == kit["spawn_frame"]
                           for item in drops(observer))

    assert not locate(host)
    assert host.call("experiment", action="pickup", kind=0, variant=variant, position=point)["ok"]
    source = host.wait(lambda: locate(host), "identify the server's kit", 5)
    box = client.wait(lambda: locate(client), "receive the server's kit", 6)
    client.move(box["position"][:3])
    return tracked(host, source), tracked(client, box)


def full_pouch(host, guest, limit):
    """Losing the guest's local count cannot authorize another carried kit."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    slot = guest.probe("lobby")["slot"]
    start = guest.probe()["position"][:3]
    point = start.copy()
    point[0] += 2

    def balance():
        return host.probe("balance", slot=slot)["packs"]

    effects = host.probe("kit-effects")["calls"]
    for count in range(balance() + 1, limit + 1):
        available, offered = approach_kit(host, guest, point)
        guest.wait(lambda: guest.probe()["health_packs"] == count and balance() == count,
                   "credit the same pouch on both sides", 6)
        guest.move(start)
        host.wait(lambda: not available() and not offered(), "retire the collected kit", 4)
    assert guest.probe("empty-pouch")["held"] == limit
    available, offered = approach_kit(host, guest, point)
    time.sleep(1)
    print(f"After a local pouch reset the guest has {guest.probe()['health_packs']}, server has {balance()}/{limit}", flush=True)
    assert balance() == limit and available() and offered()
    assert host.probe("kit-effects")["calls"] == effects
    guest.move(start)
    before = host.probe()["health_packs"]
    host.move(point)
    host.wait(lambda: host.probe()["health_packs"] == before + 1, "collect the refused kit", 5)
    assert host.probe("kit-effects")["calls"] == [*effects[:5], effects[5] + 1]
    guest.wait(lambda: not offered() and not available(), "retire the host's pickup", 5)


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


def tivliz_pickup(host, guest):
    """Exchange the guest's equipped weapon for the launcher embedded in the first cable reel."""
    initial = contents(guest)
    launcher = next(item for item in initial["items"] if item["kind"] == 2 and item["variant"] == 6 and item["key"])
    x, y, z = launcher["position"][:3]
    origin = host.probe()["position"][:3]
    assert math.dist(origin, (x, y, z)) > 50
    guest.move([x, y - .12, z - .62])
    guest.wait(lambda: contents(guest).get("nearest") == launcher["index"], "detect the launcher")
    time.sleep(.7)
    feet = guest.probe()["position"]
    trace = host.probe("surface", **{"from": [feet[0], feet[1] + 1.07, feet[2]], "to": [x, y + .08, z]})
    assert not trace["clear"] and trace["normal"][1] > .9 and .08 < trace["point"][1] - y < .16, trace
    guest.key("f", .78)
    guest.wait(lambda: [6, 1] in contents(guest)["slots"], "receive the RPG with its rocket", 7)
    for client in (host, guest):
        client.wait(lambda: all(item["key"] != launcher["key"] for item in contents(client)["items"]),
                    "retire the placed RPG", 5)
        replacements = [item for item in drops(client) if item["kind"] == 2 and
                        item["rounds"] == initial["slots"][initial["active"]][1]]
        assert len(replacements) == 1, replacements
    assert math.dist(host.probe()["position"][:3], origin) < 1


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
    # Put first aid at the foot of the dropped weapon. A full player must
    # leave it available to the party without ever reserving it.
    point = last["position"][:3]
    assert host.call("experiment", action="pickup", kind=0, variant=1, position=point)["ok"]
    guest.wait(lambda: drop_of(guest, 0), "receive the overlapping first aid", 6)
    full = guest.probe()["health"]
    effects = host.probe("kit-effects")["calls"]
    guest.move(point)
    guest.wait(lambda: contents(guest).get("nearest") == drop_of(guest, 2)["index"],
               "offer the dropped weapon", 5)
    time.sleep(1)

    tickets = link.tickets
    claim, commit, cancel = 2, 6, 7
    kit, weapon = 0, 2
    assert not tickets(claim, kit), link.pickups
    # Wound the player and delay the host's grant. Interact must supersede
    # the automatic claim even while its reply is still on the wire.
    link.block = "world"
    try:
        assert host.probe("hurt", slot=guest.probe("lobby")["slot"], amount=full * .35)["ok"]
        pending = guest.wait(lambda: tickets(claim, kit), "claim first aid while injured", 5)
        guest.wait(lambda: link.grants.intersection(pending), "hold the first-aid grant", 4)
        guest.key("f", .35)
        guest.wait(lambda: tickets(cancel, kit) == pending and tickets(claim, weapon),
                   "cancel first aid and claim the weapon with one press", 4)
    finally:
        link.block = None
    guest.wait(lambda: contents(guest)["slots"] == carried and not drops(host)
               and not drops(guest), "recover the original magazine and use first aid", 8)
    # Dropping the gun also commits a transfer. Only match the tickets
    # originally sent as pickup claims, never the deposit.
    def collected(kind):
        return tickets(commit, kind) & tickets(claim, kind)

    guest.wait(lambda: len(collected(kit)) == len(collected(weapon)) == 1,
               "commit both pickups exactly once", 4)
    assert collected(kit).isdisjoint(pending)
    expected = math.hypot(full * .65, full * .5)
    guest.wait(lambda: abs(guest.probe()["health"] - expected) < .001, "credit native first aid once", 5)
    assert not contents(guest)["packs"]
    assert host.probe("kit-effects")["calls"] == effects
    assert link.filtered
    print("Full health left first aid free, Interact superseded an outstanding claim, both pickups committed once")
    assert link.dropped and link.duplicates
    print(f"Guest weapon settled and was retrieved with {link.dropped} lost and {link.duplicates} duplicate packets")

    # BLACK still runs pickup contacts during the fall. Hold a fresh grant
    # until that transition and make the survivor collect the same item.
    # First aid can leave the server balance just below full. Move outside
    # the real contact volume before introducing the second kit.
    away = [start[0] + 3, start[1], start[2]]
    guest.move(away)
    guest.wait(lambda: math.dist(guest.probe()["position"][:3], point) > 2, "leave the kit radius", 5)
    before = tickets(claim, kit)
    assert host.call("experiment", action="pickup", kind=kit, variant=1, position=point)["ok"]
    guest.wait(lambda: drop_of(guest, kit), "receive a second first-aid kit", 6)
    # Contact can be immediate when the player is already in the pickup radius.
    # Stall grants before changing eligibility, including on low latency TCP.
    link.block = "world"
    try:
        assert host.probe("hurt", slot=guest.probe("lobby")["slot"], amount=full * .35)["ok"]
        guest.move(point)
        delayed = guest.wait(lambda: link.grants.intersection(tickets(claim, kit) - before),
                             "hold the grant during knockdown", 5)
        assert delayed.isdisjoint(tickets(commit, kit)) and drop_of(guest, kit)
        guest.probe("down")
        guest.wait(lambda: guest.probe()["state"] in (2, 3), "fall with a reservation", 4)
    finally:
        link.block = None
    assert host.call("player", action="health", fraction=1.)["ok"]
    wounded = host.probe()["health"] * .35
    assert host.call("player", action="health", fraction=.35)["ok"]
    host.move(point)
    guest.wait(lambda: delayed <= tickets(cancel, kit), "cancel the downed player's claim", 6)
    host.wait(lambda: not drops(host), "release the kit to the survivor", 6)
    guest.wait(lambda: not drops(guest), "retire the survivor's pickup on the guest", 6)
    assert abs(host.probe()["health"] - math.hypot(wounded, full * .5)) < .001
    assert host.probe("kit-effects")["calls"] == [effects[0] + 1, *effects[1:]]
    assert collected(kit).isdisjoint(delayed) and guest.probe()["state"] in (2, 3)
    print("Knockdown released first aid to the survivor despite a delayed grant")


def interrupted_drop(host, guest, link):
    """Fall between reserving a weapon slot on the host and removing the guest's weapon."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    carried = contents(guest)["slots"]
    offer, commit, cancel = 3, 6, 7
    weapon = 2
    link.block = "world"
    try:
        guest.key("b", .1)
        pending = guest.wait(lambda: link.grants.intersection(link.tickets(offer, weapon)),
                             "reserve a weapon slot on the host", 8)
        assert drop_of(host, weapon) and not drop_of(guest, weapon)
        guest.probe("down")
        guest.wait(lambda: guest.probe()["state"] in (2, 3), "fall during a weapon drop", 4)
    finally:
        link.block = None
    guest.wait(lambda: pending <= link.tickets(cancel, weapon) and not drops(host) and not drops(guest),
               "cancel the uncommitted weapon drop", 6)
    assert pending.isdisjoint(link.tickets(commit, weapon))
    assert sorted(contents(guest)["slots"]) == sorted(carried)
    print("Guest kept both weapons and magazines, host retired the uncommitted drop")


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
    assert len(host.probe("balance", slot=guest.probe("lobby")["slot"])["slots"]) == 2
    print("The guest recovered one original magazine across a session timeout", flush=True)


def seat_change(party, host, guest, link, ready):
    """Reconnect after someone else has occupied the seat. No name or seat owns a kit."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    assert guest.probe("lobby")["slot"] == 1
    original = contents(guest)["slots"]
    guest.key("a", .78)
    time.sleep(.6)
    guest.key("b", .1)
    weapon = landed(host, guest, 2)
    before = contents(guest)["slots"]
    assert sum(gun[0] >= 0 for gun in before) == 1
    assert host.probe("hurt", slot=1, amount=150)["ok"]
    guest.wait(lambda: guest.probe()["health"] == 1050, "receive server wound")
    departure = guest.probe()["position"][:3]
    restores = guest.lines().count("multiplayer: restored ")
    link.block = "both"
    try:
        host.wait(lambda: host.probe()["members"] == 1 and not guest.probe()["members"],
                  "vacate the seat after a broken connection", 21)
        other = party.add("Replacement")
        other.join()
        ready(host, other)
        assert other.probe("lobby")["slot"] == 1
        assert contents(other)["slots"] == original and other.probe()["health"] == 1200
    finally:
        link.block = None
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") > restores and settled(guest, 1),
               "rejoin the room on another seat", 25)
    assert guest.probe("lobby")["slot"] == 2
    guest.wait(lambda: guest.probe()["health"] == 1050, "retain server wound after reconnect", 6)
    assert math.dist(guest.probe()["position"][:3], departure) < .6
    assert contents(guest)["slots"] == before
    assert len(host.probe("balance", slot=2)["slots"]) == 1
    assert len(host.probe("balance", slot=1)["slots"]) == 2
    guest.wait(lambda: drop_of(guest, 2), "restore the released weapon", 8)
    guest.move(weapon["position"][:3])
    time.sleep(.7)
    # Keep the reliable pickup request flowing while the last control
    # datagram expires. Movement must stop until a fresh sample arrives.
    link.block = "controls"
    try:
        host.wait(lambda: host.probe("locomotion", slot=2)["age"] > 160, "expire the last control", 3)
        assert not host.probe("locomotion", slot=2)["playing"]
        assert not link.tickets(2, 2)
        with guest.holding("f"):
            guest.wait(lambda: link.tickets(2, 2), "deliver a claim without a control sample", 2)
            time.sleep(.08)
            assert drop_of(host, 2) and len(host.probe("balance", slot=2)["slots"]) == 1
            link.block = None
            time.sleep(.55)
    finally:
        link.block = None
    assert len(link.tickets(2, 2)) == 1
    guest.wait(lambda: contents(guest)["slots"] == original and not drops(host) and not drops(other)
               and not drops(guest), "collect only once after seat reuse", 8)
    assert len(host.probe("balance", slot=2)["slots"]) == 2
    print("Returning guest kept one weapon, 1050 HP and position on seat 2. Seat 1 received its own fresh kit.")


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


def slope_drop(host, guest):
    """Reproduce a rifle clipping Veblensk's slope, then let a second one fall normally."""
    def floor(x, z):
        hit = host.probe("surface", **{"from": [x, 0., z], "to": [x, -15., z]})
        assert not hit["clear"] and not hit["prop"] and hit["normal"][1] > .6, hit
        return hit["point"][1]

    for x, z, offset, velocity in ((-44.412, 36.658, -.17, [-1.21, -4.2, .53]),
                                   (-40.82, 36.848, 3., [0., -1., 0.])):
        # The first origin and velocity were measured as an enemy rifle
        # passed through the sloping sector beside the first street.
        origin = [x, floor(x, z) + offset, z]
        previous = {(i["index"], i["spawn_frame"]) for i in drops(host)}
        assert host.probe("loose", variant=5, point=origin, velocity=velocity)["ok"]

        def new_rifle():
            return next((i for i in drops(host) if i["kind"] == 2 and i["variant"] == 5
                         and abs(i["position"][0] - x) < 2 and abs(i["position"][2] - z) < 2
                         and (i["index"], i["spawn_frame"]) not in previous), None)

        rifle = host.wait(new_rifle, "allocate a live rifle on the slope", 4)
        assert rifle["dynamic"] and rifle["rounds"] == 60, rifle
        if offset > 0:
            assert rifle["position"][1] > origin[1] - 1, rifle
        time.sleep(2.4)
        landed = new_rifle()
        assert landed and all(landed[k] == rifle[k] for k in ("index", "spawn_frame", "rounds")), landed
        px, py, pz = landed["position"][:3]
        gap = py - floor(px, pz)
        assert -.025 < gap < .4, (gap, landed)
        guest.wait(lambda: matching_drops(host, guest), "agree on the landing and magazine", 6)
        print(f"Rifle {landed['index']} retained {landed['rounds']} rounds, centre {gap:.3f} m above terrain", flush=True)
        if offset < 0:
            before = {weapon for weapon, _ in contents(guest)["slots"]}
            seat = guest.probe("lobby")["slot"]
            take(guest, landed["position"])

            def received():
                gained = [(weapon, rounds) for weapon, rounds in contents(guest)["slots"]
                          if weapon >= 0 and weapon not in before]
                if len(gained) != 1 or gained[0][1] != landed["rounds"]:
                    return False
                stock = host.probe("balance", slot=seat)["slots"]
                return any(tuple(slot[:2]) == gained[0] for slot in stock) and not any(
                    item["index"] == rifle["index"] and item["spawn_frame"] == rifle["spawn_frame"]
                    for item in drops(host)) and matching_drops(host, guest)

            guest.wait(received, "collect the recovered magazine once on both machines", 10)
            print("Guest recovered the fallen rifle with the server's magazine", flush=True)


def busy_pool(host, guest):
    """Both donors can drop even when every native entry belongs to the squad or a script."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    start = host.probe()["position"][:3]
    original = contents(host)
    for i in range(original["capacity"] - original["occupied"]):
        point = [start[0] - 2.5 + .55 * (i % 8), start[1] + .2, start[2] + 2.6 + .28 * (i // 8)]
        assert host.call("experiment", action="pickup", kind=1, variant=3, position=point)["ok"]
    guest.wait(lambda: contents(guest)["occupied"] == original["capacity"] and matching_drops(host, guest),
               "fill both native pools near the squad", 10)

    def bindings():
        return [(i["index"], i["spawn_frame"], i["key"]) for i in contents(host)["items"]]

    before = bindings()
    assert len(before) == original["capacity"]
    for count, client in enumerate((guest, host), 1):
        weapons = contents(client)["slots"]
        client.key("b", .1)
        expected = original["capacity"] + count
        client.wait(lambda: all(contents(c)["occupied"] == expected for c in (host, guest))
                    and matching_drops(host, guest), "replicate the extra drop without eviction", 8)
        assert sum(w[0] >= 0 for w in contents(client)["slots"]) == sum(w[0] >= 0 for w in weapons) - 1
        assert bindings()[:len(before)] == before
        for peer in (host, guest):
            extras = [item for item in drops(peer) if item["index"] >= original["capacity"]]
            assert len(extras) == count and all(item["kind"] == 2 for item in extras), extras
    print("Both transfers succeeded with every original slot intact", flush=True)


def full_drops(party, host, guest, ready):
    """Extend a full pool, admit a late peer and collect the new weapons without displacing loose pickups."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    start = host.probe()["position"][:3]
    original = contents(host)

    def scripts():
        return {(i["key"], i["index"], i["spawn_frame"]) for i in contents(host)["items"] if i["key"]}

    def boxes():
        return sorted(tuple(round(v, 2) for v in i["position"][:3]) for i in drops(host) if i["kind"] == 1)

    def weapons():
        return [i for i in drops(host) if i["kind"] == 2]

    def full(*others):
        expected = original["capacity"] + len(weapons())
        return (all(contents(c)["occupied"] == expected for c in (host, *others))
                and matching_drops(host, *others))

    protected = scripts()
    # Two landings on opposite sides of the Foundry stairs. A player on
    # either landing can bring the two boxes into range without taking them.
    stairs = ([start[0] - 16, 14.1, start[2] + 8], [start[0] - 12, 15.73, start[2] - 12])
    pairs = [set(), set()]
    for i in range(original["capacity"] - original["occupied"]):
        if i < 4:
            x, y, z = stairs[i // 2]
            point = [x - 2.6 - .15 * (i % 2), y + .1, z]
            pairs[i // 2].add(tuple(round(v, 2) for v in point))
        else:
            point = [start[0] - 4 - .38 * (i % 8), start[1], start[2] - 3 - .38 * (i // 8)]
        assert host.call("experiment", action="pickup", kind=1, variant=3, position=point)["ok"]
    guest.wait(lambda: full(guest), "fill all native slots on both sides", 10)
    supplies = boxes()
    assert all(pair.issubset(supplies) for pair in pairs) and protected
    carried = {c: contents(c)["slots"] for c in (host, guest)}
    for client in (guest, host):
        client.look(-math.pi * .5, 0)
    time.sleep(.5)
    for count, client in enumerate((guest, host), 1):
        client.key("b", .1)
        client.wait(lambda: len(weapons()) == count and full(guest), "make room for the weapon", 8)
        assert sum(slot[0] >= 0 for slot in contents(client)["slots"]) == 1
        assert scripts() == protected and boxes() == supplies
        assert all(i["rounds"] == original["slots"][0][1] for i in weapons())
        print(f"{client.name} dropped in a full pool without changing any of {len(protected)} mission items", flush=True)

    for visit in range(6):
        guest.move(stairs[visit % 2])
        guest.wait(lambda: boxes() == supplies and full(guest), "keep both landings populated", 6)
        assert scripts() == protected and len(weapons()) == 2
    print("Both landings stayed populated through six visits", flush=True)
    guest.move(start)

    late = party.add("Late")
    late.join()
    ready(host, late)
    late.wait(lambda: full(guest, late), "load exactly the live contents of the pool", 10)
    for count, client in enumerate((guest, host), 1):
        take(client, weapons()[0]["position"])
        client.wait(lambda: len(weapons()) == 2 - count and full(guest, late), "retire the collected weapon on all three peers", 8)
        assert contents(client)["slots"] == carried[client], contents(client)["slots"]
        assert scripts() == protected and boxes() == supplies
    assert boxes() == supplies
    print(f"All three matched after recovering both magazines and all {len(supplies)} original boxes", flush=True)


def leave_weapon(host, start):
    """Collect the pistol next to the script-reserved ammo and leave it at spawn."""
    initial = contents(host)
    assert sum(i[0] >= 0 for i in initial["slots"]) == 1
    pistol = next(i for i in initial["items"] if i["key"] == 0x72AE2D2C5039B325)
    take(host, pistol["position"])
    host.wait(lambda: all(w[0] >= 0 for w in contents(host)["slots"]), "collect the mission pistol", 6)
    carried = contents(host)["slots"]
    host.wait(lambda: not contents(host)["busy"], "finish the draw", 6)
    host.move(start)
    host.look(-math.pi * .5, 0)
    before = {i["index"]: i["spawn_frame"] for i in drops(host)}
    host.key("b", .1)

    def released():
        return next((i for i in drops(host) if i["kind"] == 2 and i["spawn_frame"] != before.get(i["index"])), None)

    item = host.wait(released, "leave the pistol for another player", 6)
    assert item["variant"] == pistol["variant"] and item["rounds"] > 0
    return item, carried


def enemy_loot(party, host, guest, ready, shooter, *, donate=False):
    """Force a native enemy drop to reuse occupied slots while one player stays at spawn."""
    guest.wait(lambda: len(patrol := enemies(host)) >= 3 and patrol.keys() == enemies(guest).keys(),
               "synchronize the street patrol", 15)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    start = host.probe()["position"][:3]
    origin = shooter.probe()["position"][:3]
    # A clear patch of the lower street, between the parked cars.
    point = [-75.13, -3.59, 29.75]
    # The host entering the street can trigger scripted deaths. Select the
    # victim after that entry, before filling the remaining pickup slots.
    shooter.move([point[0], point[1], point[2] - 3.7])
    time.sleep(1)
    patrol = enemies(host)
    target = min(patrol, key=lambda k: math.dist(patrol[k]["position"][:3], point))
    assert host.call("enemy", action="move", slot=patrol[target]["slot"], position=point, heading=math.pi)["ok"]
    # Exercise both native poses. An absolute aim height of 1.2 m clears the
    # crouched soldier's head and used to skip the entire drop assertion.
    crouch = shooter is guest
    assert host.probe("stance", target=target, crouch=crouch)["requested"] == target
    wait_for_target(host, guest, target, point, crouch=crouch)
    donation = leave_weapon(host, start) if donate else None
    pool = contents(host)
    for index in range(pool["capacity"] - pool["occupied"]):
        position = [start[0] - .35 * index, start[1] + .1, start[2] + 4.8]
        assert host.call("experiment", action="pickup", kind=1, variant=3, position=position)["ok"]
    guest.wait(lambda: contents(guest)["occupied"] == pool["capacity"] and matching_drops(host, guest),
               "fill both pickup pools", 9)
    full = contents(host)
    frames = {item["index"]: item["spawn_frame"] for item in full["items"]}
    assert len(frames) + (full["dormant"] if donate else 0) == full["occupied"] == pool["capacity"]
    if donate:
        assert full["dormant"] == 1
        print("One consumed script pickup retained its slot", flush=True)

    # Veblensk can reuse a dead soldier's script key across the street.
    def present():
        victim = enemies(host).get(target)
        return victim and math.dist(victim["position"][:3], point) < 6

    assert present()
    distance = math.dist(guest.probe()["position"][:3], host.probe()["position"][:3])
    assert distance > 65
    initial = shooter.probe()
    for _ in range(5):
        if not present():
            break
        aim_at_torso(shooter, enemies(shooter)[target])
        shooter.key("Mouse1", .32)
        time.sleep(.25)
    try:
        shooter.wait(lambda: shooter.probe()["kills"] == initial["kills"] + 1 and not present(),
                     "kill one distant enemy with live rounds", 5)
    except TimeoutError:
        print(f"{shooter.name} started with {initial['rounds']} rounds and {initial['kills']} kills, target {target}")
        for client in (host, guest):
            player = client.probe()
            actors = [(a["slot"], a["health"], a["state"], a["height"], a["position"][:3])
                      for a in client.probe("actors")["actors"] if a["key"] == target]
            print(f"{client.name} now has {player['rounds']} rounds and {player['kills']} kills, target copies {actors}")
        raise
    shooter.move(origin)

    def replacements():
        return [item for item in drops(host) if frames.get(item["index"]) != item["spawn_frame"]]

    host.wait(lambda: any(item["kind"] == 2 for item in replacements()), "allocate another slot for a rifle", 6)
    guest.wait(lambda: matching_drops(host, guest), "replicate every added item under packet loss", 9)
    late = party.add("Late")
    late.join()
    ready(host, late)
    guest.move(point)
    time.sleep(1)
    guest.wait(lambda: matching_drops(host, guest, late), "revisit the same drops after late join", 9)
    rifles = [item for item in replacements() if item["kind"] == 2 and math.dist(item["position"][:3], point) < 6]
    assert len(rifles) == 1, rifles
    print(f"{shooter.name} killed a soldier with players {distance:.1f} m apart and all {pool['capacity']} slots occupied", flush=True)
    assert all(item["index"] >= pool["capacity"] for item in replacements())
    remaining = {item["index"]: item["spawn_frame"] for item in contents(host)["items"]}
    assert frames.items() <= remaining.items()
    print(f"All three players matched {len(drops(host))} drops including {len(replacements())} new slots", flush=True)
    if donation:
        original, carried = donation
        pistol = next(i for i in drops(host) if i["index"] == original["index"])
        assert all(pistol[k] == original[k] for k in ("spawn_frame", "kind", "variant", "rounds")), pistol
        take(host, pistol["position"])
        host.wait(lambda: contents(host)["slots"] == carried and matching_drops(host, guest, late),
                  "recover the same pistol and retire it for both peers", 10)
        print(f"Recovered the original {pistol['rounds']} rounds after enemy loot and a late join", flush=True)
    if shooter is host:
        # The original guest never saw the attack up close. Check that the replica
        # is a usable weapon, including its magazine, and retires on all three peers.
        rifle = rifles[0]
        weapon = patrol[target]["weapon"]
        players = host, guest, late
        assert all(weapon not in [w[0] for w in contents(c)["slots"]] for c in players)

        def instances():
            return {(item["index"], item["spawn_frame"]) for item in drops(host)
                    if item["kind"] == 2 and item["variant"] == rifle["variant"]}

        # Other deaths leave identical AKs nearby. Their original slots must survive.
        remaining = instances()
        remaining.remove((rifle["index"], rifle["spawn_frame"]))
        take(guest, rifle["position"])

        def collected():
            if instances() != remaining:
                return False
            for client in players:
                inventory = contents(client)
                magazines = [rounds for slot, rounds in inventory["slots"] if slot == weapon]
                if magazines != ([rifle["rounds"]] if client is guest else []):
                    return False
            return matching_drops(host, guest, late)

        guest.wait(collected, "take the distant rifle once and retire it everywhere", 12)
        print(f"Only the distant guest recovered {patrol[target]['held']} with {rifle['rounds']} rounds", flush=True)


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


def shared_pickups(party, host, guest, ready):
    """Claims follow the member even after the host frees the original native slot."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    assert host.probe("rules")["exclusive"] == guest.probe("rules")["exclusive"] == 0
    origin = host.probe()["position"][:3]
    away = guest.probe()["position"][:3]
    kit = next(i for i in contents(host)["items"] if i["kind"] == 0 and i["variant"] == 0)
    where = kit["position"][:3]

    def present(client):
        return any(i["key"] == kit["key"] for i in contents(client)["items"])

    def collect(client, point, count):
        client.move(point)
        client.wait(lambda: contents(client)["packs"] == count, f"receive kit {count}", 6)
        time.sleep(.65)
        assert contents(client)["packs"] == count

    collect(host, where, 1)
    host.move(origin)
    assert not present(host) and present(guest)
    collect(guest, where, 1)
    guest.move(away)
    assert not present(guest)

    # No script key. The host frees the native object first. One current
    # guest and one late member must still be able to collect their portions.
    assert host.call("experiment", action="pickup", kind=0, variant=0, position=where)["ok"]
    box = guest.wait(lambda: drop_of(guest, 0), "see the loose pack", 5)
    collect(host, box["position"][:3], 2)
    host.move(origin)
    assert not drops(host) and drop_of(guest, 0)
    collect(guest, box["position"][:3], 2)
    guest.move(away)
    assert not drops(guest)
    late = party.add("Late")
    late.join()
    ready(host, late)
    late.wait(lambda: present(late) and drop_of(late, 0), "receive both personal items", 6)
    collect(late, where, 2)
    assert not present(late) and not drops(late)
    assert all(contents(c)["packs"] == 2 for c in (host, guest, late))
    print("Each member received both a script kit and a loose pack after the host collected first", flush=True)

    # Passing equipment between players never creates one copy per guest.
    give(host, 2)
    donated = landed(host, guest, 0)
    host.move(away)
    collect(guest, donated["position"][:3], 3)
    guest.wait(lambda: all(not drops(c) for c in (host, guest, late)), "retire the transferred kit", 6)
    assert [contents(c)["packs"] for c in (host, guest, late)] == [1, 3, 2]
    print("One donated kit remained one kit with exclusivity off", flush=True)
