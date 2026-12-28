"""Follow native area scripts and unit transitions using their actual level transforms."""

import math
import time

from combat import enemies


LEVELS = {0: 1, 1: 5, 3: 5, 4: 7, 5: 7, 6: 7, 7: 3, 8: 7}


def centre(area):
    """Invert the script's world-to-box transform at its origin."""
    matrix = area["inverse"]
    return [-sum(matrix[3][j] * matrix[i][j] for j in range(3)) for i in range(3)]


def triggers(client, scripts=False):
    return {row["id"]: row for row in client.probe("areas", scripts=scripts)["areas"]}


def enter(client, operation, unit):
    """Move into an actual one-shot volume, leaving all decisions to the dispatcher."""
    areas = triggers(client)
    matches = [row for row in areas.values() if row["operation"] == operation and row["unit"] == unit]
    assert matches, (client.name, operation, unit, [(v["operation"], v["unit"]) for v in areas.values()])
    item = next((row for row in matches if row["armed"]), matches[0])
    client.move(centre(item))


def pose(client):
    state = client.probe()
    return next(row for row in state.get("players", []) if row["slot"] == state["slot"])


def settled(client, unit):
    return at_unit(client.probe(), unit)


def at_unit(state, unit):
    return (state.get("unit") == unit and not state["transition"] and not state["stalled"]
            and state["state"] == 0 and state["control"] and len(state["players"]) >= 2
            and all(player["ready"] and not player["joining"] and player["unit"] == unit
                    and not player["down"] for player in state["players"]))


def activate(leader, other, unit):
    if not pose(leader)["next"]:
        enter(leader, 1, unit)
    for client in (leader, other):
        client.wait(lambda: pose(client)["next"] and not client.probe()["transition"],
                    f"activate unit {unit + 1}", 12)


def wait_at_door(leader, other, unit):
    """Cross with one participant and prove the previous unit remains resident."""
    enter(leader, 2, unit + 1)
    leader.wait(lambda: pose(leader)["waiting"] == unit + 1, "wait for the squad", 6)
    time.sleep(.4)
    for client in (leader, other):
        state = client.probe()
        assert at_unit(state, unit), (client.name, unit, state.get("unit"), state["transition"], state["players"])


def squad_fall(host, guest):
    """An enemy-model partner must keep its controller through Treneska's six-metre drop."""
    activate(host, guest, 1)
    wait_at_door(host, guest, 1)
    spawn = host.lines().count("multiplayer: partner 1 actor ")

    def partner():
        actors = host.probe("actors")["actors"]
        players = [actor for actor in actors if actor["partner"] == 1]
        assert len(players) == 1 and "assembly" in players[0], players
        return players[0]

    before = partner()
    assert before["type"] not in (29, 30, 31) and not before["kinematic"]
    door = next(area for area in triggers(guest).values() if area["operation"] == 2 and area["unit"] == 2)
    start = centre(door)
    guest.move(start)
    for client in (host, guest):
        client.wait(lambda: settled(client, 2), "advance after falling through the gate", 15)
    # The streaming transition can finish while both characters are still
    # airborne. Compare live heights until the host and both guest poses land.
    def landed():
        heights = [host.probe()["position"][1], partner()["position"][1], guest.probe()["position"][1]]
        return max(heights) < start[1] - 5 and max(heights) - min(heights) < .2

    host.wait(landed, "reach the lower floor on both machines", 4)
    floor = host.probe()["position"][1]
    time.sleep(.35)
    after = partner()
    assert landed() and abs(after["position"][1] - floor) < .35
    assert after["state"] == 0 and before["slot"] == after["slot"]
    assert host.lines().count("multiplayer: partner 1 actor ") == spawn
    print(f"Partner fell {start[1] - after['position'][1]:.1f} metres and kept controller {after['slot']}", flush=True)


def approach(host, player, offset=0.):
    """Start close enough to walk through the first Foundry gate."""
    # The first Foundry gate runs north-south. Approach it from the east
    # under player control so the sweep has a real entry direction.
    door = next(area for area in triggers(host).values() if area["operation"] == 2 and area["unit"] == 2)
    x, y, z = centre(door)
    player.move([x + door["half"][0] + .8, y - door["half"][1] + .1, z + offset], -math.pi / 2)
    time.sleep(.8)


def waiting(clients, *targets):
    """Check the same squad decision on each machine while unit one stays playable."""
    for client in clients:
        state = client.probe()
        if not at_unit(state, 1) or {p["slot"]: p["waiting"] for p in state["players"]} != dict(enumerate(targets)):
            return False
    return True


def door_assist(host, guest, last):
    """Back out after the server lands directly alongside a waiting player."""
    clients = (host, guest, last)
    activate(guest, host, 1)
    approach(host, guest)
    with guest.holding("w"):
        guest.wait(lambda: pose(guest)["waiting"] == 2, "approach from the east", 3)
    guest.wait(lambda: waiting(clients, 0, 2, 0), "confirm the first arrival", 4)
    host.key("j", 1.7)
    host.wait(lambda: waiting(clients, 2, 2, 0), "land with the guest inside the door", 6)
    guest.key("s", .63)
    # Walk along the wall, then east. Placement reset the host's previous
    # position, so the door must remember which way the first guest came.
    host.look(0.)
    host.key("w", 1.25)
    host.look(math.pi / 2)
    host.key("w", 1.5)
    host.wait(lambda: waiting(clients, 0, 0, 0), "both retreat through the near side", 4)
    guest.key("w", .35)
    guest.wait(lambda: waiting(clients, 0, 2, 0), "return to the doorway", 4)
    enter(last, 2, 2)
    last.wait(lambda: waiting(clients, 0, 2, 2), "wait for the host alone", 5)
    time.sleep(.5)
    assert waiting(clients, 0, 2, 2)
    host.key("s", .55)
    for client in clients:
        client.wait(lambda: settled(client, 2), "advance after the host re-enters", 15)
    print("Both players backed out after regroup and the guests waited for the host's new crossing", flush=True)


def door_regroup(host, guest):
    """A physical retreat and a regroup must each cancel the earlier crossing."""
    activate(guest, host, 1)
    approach(host, guest)
    clients = (host, guest)
    assert waiting(clients, 0, 0)
    for attempt in range(2):
        with guest.holding("w"):
            guest.wait(lambda: waiting(clients, 0, 2), "confirm the guest at the door on both copies", 2)
        if not attempt:
            guest.key("s", .56)
            guest.wait(lambda: waiting(clients, 0, 0), "cancel the crossing by backing out", 4)
            print("Both players saw the guest enter and retreat on foot", flush=True)
    before = guest.lines().count("multiplayer: regrouped ")
    guest.key("j", 2.25)
    guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") > before, "regroup from the door", 5)

    def together(client):
        players = client.probe()["players"]
        return (len(players) == 2 and all(row["unit"] == 1 and not row["waiting"] for row in players)
                and math.dist(players[0]["feet"], players[1]["feet"]) < 6)

    for client in (host, guest):
        client.wait(lambda: together(client), "observe both players back in unit one", 5)
    wait_at_door(host, guest, 1)
    enter(guest, 2, 2)
    for client in (host, guest):
        client.wait(lambda: settled(client, 2), "advance together on the next crossing", 15)
    print("Regroup cancelled the old crossing. Both players reached unit two on the next one", flush=True)


def boundary_loss(host, guest, link):
    """Hold the old buffer across a stale pose, a reconnect and a real departure."""
    origin = guest.probe()["position"][:3]
    activate(guest, host, 1)
    wait_at_door(guest, host, 1)
    crossing = guest.probe()["position"][:3]
    approach(host, host, 1.15)
    loads = [pose(c)["load"] for c in (host, guest)]
    link.block = "both"
    guest.wait(lambda: len(guest.probe()["players"]) == 1, "expire only the host position", 5)
    assert waiting((host,), 0, 2)
    # The body stayed inside the gate, but its last input is too old for
    # the host to release the previous unit even when both players arrive.
    with host.holding("w"):
        host.wait(lambda: waiting((host,), 2, 2), "hold both players at the silent gate", 3)
    time.sleep(.5)
    assert waiting((host,), 2, 2)
    host.key("s", .8)
    host.wait(lambda: waiting((host,), 0, 2), "back away before restoring the link", 3)
    assert guest.probe()["members"] == 3 and pose(guest)["waiting"] == 2
    assert host.probe()["unit"] == guest.probe()["unit"] == 1
    link.block = None
    guest.wait(lambda: settled(host, 1) and settled(guest, 1), "recover the same door", 6)
    assert pose(guest)["waiting"] == 2
    guest.wait(lambda: enemies(host) and enemies(host).keys() == enemies(guest).keys(),
               "recover the patrol in the retained unit", 9)
    print("Both players kept unit one and its patrol while positions expired", flush=True)
    link.block = "down"
    guest.wait(lambda: not guest.probe()["members"], "wait for readmission", 19)
    time.sleep(.5)
    assert guest.probe()["unit"] == 1
    link.block = None
    guest.wait(lambda: settled(host, 1) and settled(guest, 1), "regroup in the same unit", 18)
    assert [pose(c)["load"] for c in (host, guest)] == loads
    # A reconnect keeps the server's last safe position. Verify the crossing
    # before moving back so only the host is through the next time.
    guest.wait(lambda: math.dist(guest.probe()["position"][:3], crossing) < 1, "return to the same gate", 6)
    guest.move(origin)
    guest.wait(lambda: not pose(guest)["waiting"] and math.dist(next(row["feet"] for row in host.probe()["players"] if row["slot"] == 1), origin) < 1,
               "back out of the gate before the host crosses", 6)
    activate(host, guest, 1)
    wait_at_door(host, guest, 1)
    guest.probe("stop")
    host.wait(lambda: host.probe()["members"] == 1 and host.probe()["unit"] == 2,
              "release the host when the other participant actually leaves", 18)
    print("Reconnected without reloading, then the host advanced after the guest left", flush=True)


def checkpoint(patient, leader):
    """Either player can reach the second gate while still waiting on their teammate."""
    activate(leader, patient, 1)
    wait_at_door(leader, patient, 1)
    enter(leader, 1, 2)
    leader.wait(lambda: leader.probe()["stalled"], "wait for the spare unit")
    patient.probe("down")
    for client in (leader, patient):
        try:
            client.wait(lambda: settled(client, 2), "release the stall and regroup in unit two", 12)
        except TimeoutError:
            for peer in (patient, leader):
                state = peer.probe()
                print(peer.name, {k: state.get(k) for k in ("unit", "stalled", "transition", "state", "players")}, flush=True)
            raise
    patient.logged("multiplayer: revived by checkpoint")
    distance = math.dist(patient.probe()["position"][:3], leader.probe()["position"][:3])
    assert .75 < distance < 6, distance
    print(f"Recovered {patient.name} {distance:.2f} m from {leader.name} after a streaming stall", flush=True)


def scripts(host, guest, current=True):
    """Two independent scripted areas shared by both players."""
    fired = []
    for source, other in ((guest, host), (host, guest)):
        areas = triggers(source, True)
        item = next(a for a in areas.values() if a["current"] == current and a["armed"] and not a["operation"]
                    and len(a.get("links", [])) >= 2)
        key = item["id"]
        assert triggers(other, True)[key]["armed"]
        source.move(centre(item))
        for client in (source, other):
            client.wait(lambda: not triggers(client, True)[key]["armed"], f"trigger {key:x} from {source.name}", 6)
        fired.append(key)
        print(f"{source.name} fired script {key:x} on both copies", flush=True)
    return fired


def late(party, host, guest, ready):
    """Join after two spent areas, then join while a teammate is waiting at a boundary."""
    players = (host, guest)
    start = [client.probe()["position"][:3] for client in players]
    keys = scripts(host, guest)
    for client, position in zip(players, start):
        client.move(position)
    time.sleep(.75)
    ally = party.add("Late")
    ally.join()
    ready(host, ally)

    def spent(client):
        areas = triggers(client, True)
        return all(key in areas and not areas[key]["armed"] for key in keys)

    ally.wait(lambda: spent(ally), "replay both one-shot scripts after leaving their volumes", 6)
    assert spent(host) and spent(guest)

    previous = None

    def population():
        nonlocal previous
        active = enemies(host).keys()
        issues = []
        if len(active) != 16:
            issues.append(f"host has {len(active)} enemies")
        for slot, client in enumerate((*players, ally)):
            if slot:
                replica = enemies(client).keys()
                if active != replica:
                    missing = sorted(map(hex, active - replica))
                    extra = sorted(map(hex, replica - active))
                    issues.append(f"{client.name} missing {missing}, extra {extra}")
            actors = client.probe("actors")["actors"]
            partners = {a["partner"] for a in actors if a["partner"] <= 8 and "assembly" in a}
            if partners != {0, 1, 2} - {slot}:
                issues.append(f"{client.name} has partners {sorted(partners)}")
        if issues and issues != previous:
            print(", ".join(issues), flush=True)
            previous = issues
        return 0 if issues else len(active)

    count = ally.wait(population, "match the entire host population on both guests", 12)
    print(f"A late arrival caught up on both scripts and {count} enemies after the squad left", flush=True)
    ally.close()
    host.wait(lambda: host.probe()["members"] == 3, "release the first late slot")
    activate(host, guest, 1)
    wait_at_door(host, guest, 1)
    enter(guest, 2, 2)
    for client in players:
        client.wait(lambda: settled(client, 2), "reach unit two", 15)
    activate(host, guest, 2)
    wait_at_door(host, guest, 2)
    ally = party.add("Arrival")
    ally.join()
    ready(host, ally)
    for client in (*players, ally):
        client.wait(lambda: settled(client, 2) and client.probe()["members"] == 7,
                    "regroup at the blocked boundary", 10)
    assert pose(host)["waiting"] == 3
    enter(guest, 2, 3)
    for client in (*players, ally):
        client.wait(lambda: settled(client, 3), "bring the late arrival along", 15)
    print("All three arrived in unit three after joining at the boundary", flush=True)


def roster(client, seats):
    """Inspect the actor pool, colliders and attached weapon models for every peer."""
    expected = seats - {client.probe()["slot"]}
    partners = [a for a in client.probe("actors", targets=True)["actors"] if a["partner"] != 15]
    assert sorted(a["partner"] for a in partners) == sorted(expected), (client.name, expected, partners)
    assert all("assembly" in a and a.get("model") for a in partners), (client.name, partners)
    return sorted((a["partner"], a["slot"], a["target_id"]) for a in partners), client.lines().count("multiplayer: partner ")


def partner_crossings(first, second, server=None, others=()):
    """Keep every remote body while alternating the leading seat at each gate."""
    players = (first, second, *others)
    observers = (server, *players) if server else players
    seats = {player.probe()["slot"] for player in players}

    def identities():
        return [roster(c, seats) for c in observers]

    initial = identities()
    visited = []

    def check(unit):
        actual = identities()
        assert actual == initial, (unit, initial, actual)
        visited.append(unit)

    travel(first, second, 5, check, others)
    assert visited == [1, 2, 3, 4, 5, 6], visited
    print(f"All {len(observers)} copies kept their original partners and equipment through five gates", flush=True)


def rejoin_pair(party, host, guest, unit, ready, check):
    """Bring in a new third player, then verify the retained bodies after departure."""
    initial = (host, guest)
    existing = {pose(peer)["slot"] for peer in initial}
    before = [roster(peer, existing)[0] for peer in initial]
    arrival = party.add(f"Arrival{unit}")
    arrival.join()
    ready(host, arrival)
    members = existing | {pose(arrival)["slot"]}
    assert len(members) == 3
    for client in (*initial, arrival):
        client.wait(lambda: settled(client, unit) and pose(client)["next"], "join the resident pair", 14)
        roster(client, members)
        check(client)
    arrival.close()
    for client in initial:
        client.wait(lambda: client.probe()["members"] == 3, "release the extra seat")
        client.wait(lambda: len([a for a in client.probe("actors")["actors"] if a["partner"] != 15]) == 1,
                    "release only the departing player's model")
    after = [roster(peer, existing)[0] for peer in initial]
    assert before == after, (unit, before, after)
    print(f"Unit {unit} retained the original bodies and weapons through a new arrival", flush=True)


def reentry(party, host, guest, level, ready):
    """Repeatedly join after a tunnel and catch up from the mission entrance."""
    checked = []

    def visit(unit):
        if unit < 2:
            return

        def active(client):
            assert any(slot["unit"] == unit + 1 and slot["active"] for slot in client.probe()["units"])

        rejoin_pair(party, host, guest, unit, ready, active)
        checked.append(unit)

    travel(host, guest, level, visit=visit)
    assert checked and checked == list(range(2, LEVELS[level])), checked


def passages(party, host, guest, level, ready):
    """Cross the one-way ambush volumes without walling in the slower player."""
    # Sample the opening at standing height, below the moving edge of each
    # blast door. In the unmodified scripts all four rays hit after entry.
    doors = {
        4: {4: (0x72ae4507a4c7d0f6, -316.44, 11.17, -12.16),
            6: (0x72ae45098d0fd0f6, -382.07, -2.63, -12.16)},
        8: {5: (0x72ae5ce01cebb141, 349.9, -35.89, -124.23),
            6: (0x72ae56ea3bebb165, 440., -68.94, -124.2)},
    }
    assert level in doors, "Use --level 4 (Asylum) or --level 8 (Gulag)"
    checked = set()

    def visit(unit):
        if unit not in doors[level]:
            return
        key, x, y, z = doors[level][unit]
        clients = (host, guest)

        def open_path(client):
            ray = client.probe("surface", **{"from": [x - 1.45, y, z], "to": [x + 1.45, y, z]})
            assert ray["clear"], (client.name, unit, hex(key), ray)

        for client in clients:
            assert triggers(client, True)[key]["armed"]
            open_path(client)
        guest.move(centre(triggers(host, True)[key]))
        for client in clients:
            client.wait(lambda: not triggers(client, True)[key]["armed"], f"replay ambush {key:x}", 6)

        # The Asylum blockers attach at once. The Gulag doors descend
        # gradually. Catch both a brief obstruction and the final position.
        until = time.monotonic() + 3
        while True:
            for client in clients:
                open_path(client)
            if time.monotonic() >= until:
                break
            time.sleep(.15)
        for client in clients:
            assert settled(client, unit) and not triggers(client, True)[key]["armed"]
        def replayed(client):
            client.wait(lambda: not triggers(client, True)[key]["armed"], "replay the door history", 6)
            open_path(client)

        rejoin_pair(party, host, guest, unit, ready, replayed)
        checked.add(unit)
        print(f"Level {level} ambush {key:x} fired on both sides and left unit {unit} open", flush=True)

    travel(host, guest, level, visit=visit)
    assert checked == doors[level].keys()


def travel(host, guest, level, visit=None, others=()):
    """Cross every boundary without using a direct unit switch."""
    players = (host, guest, *others)
    loads = [pose(c)["load"] for c in players]
    for unit in range(1, LEVELS[level]):
        leader, other = (host, guest) if unit % 2 else (guest, host)
        activate(leader, other, unit)
        for client in others:
            client.wait(lambda: pose(client)["next"] and not client.probe()["transition"], "load adjacent unit", 16)
        if visit:
            visit(unit)
        if unit + 1 == LEVELS[level] and not any(
                a["operation"] == 2 and a["unit"] == unit + 1 for a in triggers(leader).values()):
            # Some final areas stay resident beside the previous one. Verify
            # the second list and its native collision buffer on every copy.
            for client in players:
                assert any(not area["current"] for area in triggers(client, True).values())
                assert not any(item["operation"] == 2 and item["unit"] == unit + 1
                               for item in triggers(client).values())
                assert any(slot["unit"] == unit + 1 and slot["active"] for slot in client.probe()["units"])
            if level == 3 and not visit:
                scripts(host, guest, current=False)
            print(f"Level {level} final unit {unit + 1} stays active alongside {unit}", flush=True)
            return
        wait_at_door(leader, other, unit)
        if others:
            # At the second door seats 4, 3, 2 and 1 land on the same point.
            # Separating the pair must preserve earlier arrivals too.
            waiting = {pose(c)["slot"]: 0 for c in players}
            waiting[pose(leader)["slot"]] = unit + 1
            for entrant in others:
                enter(entrant, 2, unit + 1)
                waiting[pose(entrant)["slot"]] = unit + 1
                for client in players:
                    client.wait(lambda: {p["slot"]: p["waiting"] for p in client.probe()["players"]} == waiting,
                                "retain every previous arrival at this door", 6)
        enter(other, 2, unit + 1)
        for client in players:
            client.wait(lambda: settled(client, unit + 1), f"reach unit {unit + 1}", 18)
        assert [pose(c)["load"] for c in players] == loads
        print(f"Level {level} unit {unit + 1} reached with {leader.name} leading", flush=True)
