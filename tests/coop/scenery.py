"""Exercise native prop damage, streamed component lists and late-join history."""

import time


def mission_links(client):
    """Return the ordered target identities in this process, including repeated activations."""
    marker = "sent link " if client.host else "received link "
    return [line.split(marker, 1)[1] for line in client.lines().splitlines() if marker in line]


def available(client, compound):
    """Return damageable placements from the current active unit."""
    return [item for item in client.probe("props", limit=128, compound=compound)["props"]
            if (item["part"] != 255) == compound]


def states(client, item):
    """Read the entire component list because native destruction can shift its indices."""
    props = client.probe("props", target=item["id"], part=256)["props"]
    return [part["state"] for part in props]


def damage(client, item):
    """Dispatch damage to the current part through BLACK's normal damage entry."""
    result = client.probe("break", target=item["id"], part=item["part"])
    assert result.get("broken") == item["id"], (item, result)


def scenery(party, host, compound):
    """Late join after destruction, then compare local damage and server transitions."""
    host.enter(7 if compound else 3)
    count = 1 if compound else 36
    initial = available(host, compound)[:count]
    assert len(initial) == count
    for item in initial:
        damage(host, item)
    guest = party.add("Guest")
    guest.join()
    guest.logged("multiplayer: regrouped")
    for item in initial:
        target = states(host, item)
        assert item["state"] not in target
        guest.wait(lambda: states(guest, item) == target, f"restore {item['id']:x} to {target}", 8)
    print(f"Late join restored {count} damaged placements", flush=True)

    for multiple in ((True,) if compound else (False, True)):
        item = next(piece for piece in available(host, multiple) if piece["next"] > 0)
        before = states(host, item)
        assert states(guest, item) == before
        damage(guest, item)
        time.sleep(.45)
        assert states(guest, item) == states(host, item) == before
        damage(host, item)
        # Chained damage can leave dead components in the table for one tick.
        time.sleep(.3)
        expected = states(host, item)
        assert before != expected
        guest.wait(lambda: states(guest, item) == expected,
                   f"mirror {item['id']:x} to {expected}", 5)
        print(f"Rejected local damage, server changed {item['id']:x} from {before} to {expected}", flush=True)
    if compound:
        late = party.add("Late")
        late.join()
        late.wait(lambda: states(late, item) == expected, "restore the complete secondary collapse", 8)
        print("Late join also reproduced the final component table", expected, flush=True)
    for client in (host, guest):
        assert "queue rejected" not in client.lines()


def vehicle(party, ready):
    """Check live durability and state after parts move, including a late join."""
    host = party.add("Host", host=True)
    host.enter(0, difficulty=3)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest = party.add("Guest")
    guest.join()
    ready(host, guest)
    targets = (0x90CD810C4DBC1E00, 0x90CD810C60D1DC00, 0x90CD810C66EA6800, 0x90CD810C60AACC00)

    def pieces(client, target):
        return client.probe("props", target=target, part=256)["props"]

    def snapshot(client, target):
        return [(item["state"], item["health"]) for item in pieces(client, target)]

    def compare(client, target):
        client.wait(lambda: snapshot(host, target) == snapshot(client, target),
                    f"match each component on {target:x}", 6)

    for target in targets:
        compare(guest, target)
        initial = snapshot(host, target)
        assert len(initial) > 1
        changed = 0
        for i in range(10):
            remaining = [p for p in pieces(host, target) if p["damageable"] and p["health"] > 0]
            if not remaining:
                break
            previous = snapshot(host, target)
            # Hit a different end of BLACK's new table after each compaction.
            damage(host, remaining[0 if i % 2 else -1])
            # A damageable piece can still be blocked by its neighbours.
            # BLACK checks that before deducting any health at 0x1E5090.
            time.sleep(.2)
            changed += snapshot(host, target) != previous
            compare(guest, target)
        assert changed >= 3 and snapshot(host, target) != initial, (target, changed)
        print(f"Live {target:x} matched {changed} changes, {len(pieces(host, target))} parts", flush=True)
    late = party.add("Late")
    late.join()
    ready(host, late)
    for target in targets:
        compare(guest, target)
        compare(late, target)
    print("Late player and active guest match all four component tables", flush=True)


def breach(party, ready):
    """Breach the entrance with a guest shotgun, then reach the scripted museum explosion."""
    import math
    from combat import enemies, equip
    from travel import centre, triggers

    host = party.add("Host", host=True, rules={"enemy_damage": .25})
    host.enter(0, difficulty=3)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest = party.add("Guest")
    guest.join()
    ready(host, guest)
    pair = (host, guest)
    equip(guest, "BG1_SHG", 4)
    time.sleep(1.5)

    def clear(client):
        ray = {"from": [-5.68, 1., 60.58], "to": [-5.68, 1., 63.2]}
        return client.probe("surface", **ray)["clear"]

    guest.move([-4.95, -.33, 57.4])
    host.move([-6.28, -.33, 58.2])
    x, _, z = guest.probe()["position"][:3]
    guest.look(math.atan2(-5.68 - x, 61.7 - z), -.098)
    time.sleep(.3)
    assert not any(clear(c) for c in pair)
    guest.key("Mouse1", .135)
    guest.wait(lambda: all(clear(c) for c in pair), "clear the entrance on both machines", 5)
    print("The guest shotgun cleared the collision on both machines", flush=True)

    def pose(client, target):
        return client.probe("props", target=target)["props"][0]["position"][:3]

    doors = (0x90CD810C664D2E00, 0x90CD810C664E2800)
    initial = [pose(host, target) for target in doors]
    host.move([-5.95, -.33, 60.3])
    host.look(.25, 0)
    host.key("w", 1.2)
    assert host.call("player", action="invulnerable", enabled=True)["ok"]
    assert host.call("enemy", action="freeze_all", enabled=False)["ok"]
    assert host.call("enemy", action="ignore", enabled=True)["ok"]
    areas = triggers(host, True)
    # Enter the actual boxes in order. Skipping the doorway leaves the tower
    # patrol unarmed and changes which counter should start the demolition.
    route = (0x38CB6E, 0x38CBBB, 0x39ABA5, 0x39C5E8, 0x38DEA9, 0x38D0BD,
             0x39B20C, 0x39B964, 0x38D0C1, 0x38DEAB, 0x38E37C, 0x39B20D)
    for key in route:
        host.move(centre(areas[0x72AE2D2C50000000 | key]))
        time.sleep(.4)
    host.move([-69.34, -3.698, 35.15])
    guest.move([-68.2, -3.698, 34.1])
    for client in pair:
        client.look(-2.38, 0)

    def exploded():
        return all(math.dist(before, pose(host, target)) > 1. for before, target in zip(initial, doors))

    for _ in range(34):
        for actor in enemies(host).values():
            for _ in range(5):
                if not host.probe("strike", target=actor["key"]).get("struck"):
                    break
                time.sleep(.035)
        time.sleep(.7)
        if exploded():
            break
    assert exploded(), [pose(host, target) for target in doors]
    time.sleep(2)
    for target in doors:
        guest.wait(lambda: math.dist(pose(host, target), pose(guest, target)) < .02,
                   f"settle the two copies of door {target:x} together", 7)
    for client, verb in ((host, "sent"), (guest, "received")):
        for key in ("72ae2d2c5039a6a4", "72ae2d2c5039abcb"):
            assert client.lines().count(f"{verb} link {key} ") == 1, (client.name, key)
    print("Each demolition fired once and both door poses settled within 2 cm", flush=True)

    # Compare the entire ordered stream, including repeated timer and counter
    # outputs. The two door links alone do not cover the mission graph.
    def same_stream():
        return mission_links(host) == mission_links(guest)

    guest.wait(same_stream, "match the full ordered script stream", 8)
    stream = mission_links(host)
    assert len(stream) > 100 and len({line.split()[2] for line in stream}) > 5
    assert sum(line.endswith(" burst") for line in stream) >= 2
    late = party.add("Late")
    late.join()
    ready(host, late)

    def caught_up():
        return mission_links(late) == [line for line in stream if not line.endswith(" burst")] + mission_links(host)[len(stream):]

    late.wait(caught_up, "restore scripts without any past explosions", 8)
    for target in doors:
        late.wait(lambda: math.dist(pose(host, target), pose(late, target)) < .02,
                  f"restore door {target:x} on late join", 7)
    guest.wait(same_stream, "keep the original guest in sync after arrival", 8)
    print(f"Matched {len(mission_links(host))} script calls in order, {len(mission_links(late))} on late join", flush=True)
    second_street(host, guest, late, areas)


def second_street(host, guest, late, areas):
    """An unacknowledged order in the plaza used to consume every AI target on guests."""
    import math
    from travel import centre

    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    players = (host, guest, late)
    seats = {c: c.probe("lobby")["slot"] for c in players}

    def roster(client):
        pool = client.probe("actors")
        bodies = {a["partner"] for a in pool["actors"] if a["partner"] != 15 and not a["state"]}
        mission = {a["key"] for a in pool["actors"] if a["partner"] == 15 and not a["state"]}
        if pool["count"] + pool["spare"] != pool["behaviours"] or bodies != set(seats.values()) - {seats[client]}:
            return None
        return mission

    # Keep the original guest in front, with the late joiner behind it.
    # Compare script identities rather than assuming local pool order.
    for key in (0x38DE08, 0x38D86A, 0x39B284, 0x39CBDA, 0x39B87A):
        x, y, z = centre(areas[0x72AE2D2C50000000 | key])
        guest.move([x, y, z])
        time.sleep(.6)
        host.move([x + 2.1, y, z + .65])
        late.move([x - 2, y, z - .8])
        time.sleep(.85)
        guest.wait(lambda: bool(live := roster(host)) and live == roster(guest) == roster(late),
                   f"balance behaviour slots and match live soldiers after {key:x}", 8)

    # Moving nameplates alone are insufficient. Verify fresh skinned draws.
    for watcher, watched in ((guest, host), (late, guest)):
        target = watched.probe()["position"][:3]
        eye = watcher.call("mission")["camera"]["position"]
        dx, dy, dz = (target[i] - eye[i] for i in range(3))
        watcher.look(math.atan2(dx, dz), math.atan2(dy + 1.08, math.hypot(dx, dz)))

        def drawn():
            return next((a["draw"] for a in watcher.probe("actors")["actors"]
                         if a["partner"] == seats[watched] and a.get("posed")), 0)

        previous = drawn()
        watcher.wait(lambda: drawn() > previous, f"draw {watched.name} from {watcher.name} on final approach", 5)
    print("Both guests retained both teammates and matched mission soldiers through the final approach", flush=True)
