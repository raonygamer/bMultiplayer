"""Validate the real projectile pools and host decisions on live mission characters."""

from concurrent.futures import ThreadPoolExecutor
import math
import statistics
import time

from lobby import pause_game, press


def projectile_side(client, shooter):
    """BLACK attributes the original to Player and its remote copies to Ally."""
    return 3 if client is shooter else 1


def in_flight(client):
    """Exclude enemy fire on Tivliz, but keep any echo on the wrong friendly side."""
    return [s for s in client.probe().get("projectiles", []) if s["side"] != 0]


def launch_counts(client, shooter):
    """Keep the friendly counters together so a short-lived echo also fails the test."""
    sides = client.probe("ordnance")["sides"]
    expected = projectile_side(client, shooter)
    return {**sides[expected], "other": [s for side, s in enumerate(sides) if side and side != expected]}


def single_launch(client, before, after, category):
    """Exactly one launch and one detonation, even when enemy fire overlaps them."""
    for field in ("hand", "launcher", "rockets", "detonated"):
        assert after[field] - before[field] == int(field in (category, "detonated")), (client.name, before, after)
    assert after["other"] == before["other"], (client.name, before, after)


def equip(shooter, weapon, rounds):
    """Stage a weapon at the server and on the owner for native firing tests."""
    assert shooter.call("player", action="weapon", weapon=weapon, rounds=rounds)["ok"]
    if shooter.host:
        return
    shooter.wait(lambda: shooter.call("mission")["player"].get("weapon") == weapon,
                 f"draw {weapon}", 8)
    host = next(c for c in shooter.party.clients if c.host and c.server)
    slot = shooter.probe("lobby")["slot"]
    equipped = shooter.probe("rewards")
    assert host.probe("issue", slot=slot, weapon=equipped["weapon"], rounds=rounds,
                      secondary=equipped["secondary"])["ok"]


def magazines(party):
    """Follow six distinct native reloads on the server and a predicted player."""
    host = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic",
                                                 "level": 3, "infinite_ammo": True})
    host.logged("multiplayer: dedicated 127.")
    guest = party.add("Guest")
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "player control")
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    slot = guest.probe("lobby")["slot"]

    def balance():
        return host.probe("balance", slot=slot)

    issue = guest.probe("inventory")
    initial = balance()
    assert sorted(issue["slots"]) == [gun[:2] for gun in initial["slots"]], (issue, initial)
    assert initial["ammo"] == issue["ammo"]
    for stem, rounds, pool, expected in (("GK1", 6, 0, 12), ("SHG", 2, 1, 6), ("RM1", 2, 1, 8),
                                         ("RPG", 1, 4, 1), ("GRL", 1, 5, 1), ("MGN", 2, 9, 6)):
        equip(guest, "BG1_" + stem, rounds)
        time.sleep(2.25)
        weapon = guest.probe("rewards")["weapon"]

        def magazine(data):
            return next((gun[1] for gun in data["slots"] if gun[0] == weapon), -1)

        assert magazine(balance()) == rounds
        if pool in (1, 4, 5):
            guest.key("Mouse1", .115)
            guest.wait(lambda: magazine(balance()) == rounds - 1, "charge one shot")
        if pool not in (4, 5):
            time.sleep(1.9 if pool == 1 else .2)
            guest.key("r", .13)
        observed = set()
        def complete():
            stock = balance()
            observed.add(magazine(stock))
            local = guest.probe()
            return (stock["ready"] and not local["weapon_state"] and
                    magazine(stock) == expected == local["rounds"])
        guest.wait(complete, "finish " + stem, 12)
        assert balance()["ammo"][pool] == guest.probe("inventory")["ammo"][pool]
        if pool == 1:
            assert set(range(2, expected + 1)) <= observed, (stem, observed)
        print(stem, "loaded", expected, "reserve", balance()["ammo"][pool], flush=True)


def launch(shooter, observers, weapon, *, close=False):
    """Compare a single native launch against its replays, including forwarding through the host."""
    if weapon and (weapon != "BG1_BNS" or shooter.call("mission")["player"]["weapon"] != weapon):
        equip(shooter, weapon, 1)
        time.sleep(3)  # The native equip animation owns the fire control.
    rocket = weapon == "BG1_RPG"
    clients = (shooter, *observers)
    for client in clients:
        client.wait(lambda: not in_flight(client), "retire the previous launch", 8)
    primary = weapon in ("BG1_GRL", "BG1_RPG")
    category = "rockets" if rocket else "launcher" if weapon else "hand"
    before = {c: launch_counts(c, shooter) for c in clients}
    fire = {c: c.probe("gunfire") for c in clients}
    slot = shooter.probe()["slot"]

    def listener(client):
        return next(a for a in client.probe("actors")["actors"] if a["partner"] == slot)

    played = {c: listener(c)["audible"] for c in observers} if weapon else {}

    def reports():
        for client in clients:
            after = client.probe("gunfire")
            expected = int(client is not shooter and bool(weapon))
            assert after["sounds"] - fire[client]["sounds"] == expected, (client.name, weapon, after)
            expected_noise = expected if client.probe()["slot"] == 0 else 0
            assert after["noises"] - fire[client]["noises"] == expected_noise, (client.name, weapon, after)
            if expected:
                voice = listener(client)
                assert voice["audible"] == played[client] + 1, (client.name, weapon, voice)
                assert voice["sample"] == ("RPG0" if rocket else "GRL0"), (client.name, weapon, voice)
                print(f"{client.name} heard {voice['sample']} from {weapon}", flush=True)

    if close:
        # The M16A2 can hit the nearby wall before even one poll sees a live projectile.
        reserve = shooter.probe("rewards")["secondary"]
        shooter.key("g", .34)
        shooter.wait(lambda: shooter.probe("rewards")["secondary"] == reserve - 1, "debit secondary reserve", 2)
        for c in clients:
            c.wait(lambda: launch_counts(c, shooter)["detonated"] > before[c]["detonated"],
                   "detonate against the wall", 2)
        impact(shooter, clients, before, category)
        reports()
        return

    seen = {}
    with ThreadPoolExecutor(max_workers=1) as pool:
        key = pool.submit(shooter.key, "Mouse1" if primary else "g", .34)
        deadline = time.monotonic() + 3
        while len(seen) != len(clients) and time.monotonic() < deadline:
            for client in clients:
                if client in seen:
                    continue
                shots = in_flight(client)
                if not shots:
                    continue
                assert len(shots) == 1, (client.name, shots)
                shot = shots[0]
                assert shot["rocket"] == rocket
                assert shot["side"] == projectile_side(client, shooter)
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
    if primary:
        assert shooter.probe()["rounds"] == 0
    for c in clients:
        c.wait(lambda: not in_flight(c), "finish the launch", 8)
    impact(shooter, clients, before, category)
    reports()
    print(f"{shooter.name} fired {weapon or 'hand grenade'} on {len(clients)} instances", flush=True)


def impact(shooter, clients, before, category):
    """Read the actual pool detonation and check for echoes and divergent blast locations."""
    after = [launch_counts(c, shooter) for c in clients]
    for c, sample in zip(clients, after):
        single_launch(c, before[c], sample, category)
        assert sample["impact"][:3] == after[0]["impact"][:3], after
    print(f"{category} detonated once at {after[0]['impact'][:3]} on {len(clients)} games", flush=True)


def ordnance(host, guest, ally, hand):
    """Check a short-range impact and firing across the map with two different loadouts."""
    if not hand:
        # Leave the guest's muzzle clear of the other two spawn capsules.
        x, y, z = host.probe()["position"][:3]
        host.move([x, y, z + 2])
        ally.move([x - 2.3, y, z + 2.5])
        time.sleep(1)
    heading = host.call("mission")["camera"]["heading"]
    if hand:
        # Tivliz starts with three real hand grenades. The bonus rifle uses its own launcher.
        if guest.call("mission")["player"]["weapon"] == "BG1_BNS":
            guest.key("e", .3)
            time.sleep(3)
        assert guest.call("mission")["player"]["weapon"] != "BG1_BNS"
        ammo = guest.probe("rewards")["ammo"][7]
        assert ammo
        guest.look(heading)
        launch(guest, (host, ally), None)
        assert guest.probe("rewards")["ammo"][7] == ammo - 1
        return
    launch(guest, (host, ally), "BG1_BNS", close=True)
    guest.look(heading)
    time.sleep(3)
    launch(guest, (host, ally), "BG1_BNS")
    launch(host, (guest, ally), "BG1_GRL")
    ally.look(heading)
    launch(ally, (host, guest), "BG1_RPG")


def enemies(client):
    """List living mission enemies by script identity instead of local character pool index."""
    return {a["key"]: a for a in client.probe("actors")["actors"]
            if a["partner"] == 15 and a["type"] >= 36 and not a["state"] and a["health"] > 0}


def wait_for_target(host, guest, key, point, *, crouch=None):
    """Wait for the guest's soldier to take the same stance at the new position."""
    def aligned():
        body = enemies(host).get(key)
        copy = enemies(guest).get(key)
        if not body or not copy or math.dist(copy["position"][:3], point) >= .2:
            return False
        if math.dist(body["position"][:3], copy["position"][:3]) >= .1 or abs(body["height"] - copy["height"]) >= .05:
            return False
        # Veblensk's riflemen settle at 1.20 m in cover and 1.65 m upright.
        if crouch is None:
            return True
        return body["height"] < 1.3 if crouch else body["height"] > 1.55

    guest.wait(aligned, "agree on target position and stance", 6)


def aim_at_torso(shooter, actor):
    """Place the crosshair below the shoulders even if the patrol froze in a crouch."""
    eye = shooter.call("mission")["camera"]["position"]
    dx, dy, dz = (actor["position"][i] - eye[i] for i in range(3))
    shooter.look(math.atan2(dx, dz), math.atan2(dy + actor["height"] * 2 / 3, math.hypot(dx, dz)))


def soldier(host, guest):
    """Follow an AI weapon change, fire and full magazine exchange at both actual draws."""
    guest.wait(lambda: enemies(host) and enemies(host).keys() == enemies(guest).keys(),
               "share the Veblensk patrol", 14)
    actors = enemies(host)
    target = max(actors, key=lambda key: actors[key]["position"][2])
    slot = actors[target]["slot"]
    x, y, z = guest.probe()["position"][:3]
    partner = next(a for a in host.probe("actors")["actors"] if a["partner"] == 1)
    assert host.call("enemy", action="ignore", enabled=False)["ok"]
    for peer in (host, guest):
        peer.look(0, -.05)
    assert host.call("enemy", action="move", slot=slot, position=[x, y, z + 4], heading=math.pi)["ok"]

    def draw(peer):
        return next((a for a in peer.probe("actors", joints=True)["actors"] if a["key"] == target), {})

    for peer in (host, guest):
        peer.wait(lambda: draw(peer).get("posed"), "retarget the patrol rifle", 10)
    assert host.probe("arm", target=target, weapon="BG1_GK1")["armed"]
    for peer in (host, guest):
        peer.wait(lambda: draw(peer).get("drawn") == "BG1_GK1", "submit the new sidearm", 10)
    assert host.call("enemy", action="target", slot=slot, target=partner["slot"])["ok"]

    def exchange(peer):
        previous = 0
        fired = detached = 0
        farthest = 0.
        seated = False
        start = time.monotonic()
        while time.monotonic() - start < 30:
            frame = draw(peer)
            if not frame.get("draw") or frame["draw"] == previous:
                continue
            previous = frame["draw"]
            assert frame["drawn"] == "BG1_GK1" and frame["posed"]
            if not frame.get("pellets"):
                continue
            if "magazine" in frame:
                farthest = max(farthest, frame["grip"])
                detached += 1
                fired = frame["pellets"]
            elif detached and frame["grip"] < .18:
                seated = True
                if frame["pellets"] > fired:
                    break
        assert detached >= 2 and farthest > .24 and seated and frame.get("pellets", 0) > fired, (
            peer.name, detached, farthest, seated, fired, frame.get("pellets"))
        print(peer.name, "AI reloaded, fired again and held the new pistol with both hands",
              detached, "detached draws, maximum reach", round(farthest, 3))

    with ThreadPoolExecutor(max_workers=1) as pool:
        other = pool.submit(exchange, guest)
        exchange(host)
        other.result()


def explosives(host, guest, link=None, *, debris=False):
    """Only the firing player gets credit, even when the host reuses a guest rocket's slot."""
    guest.wait(lambda: len(enemies(host)) >= 3 and enemies(host).keys() == enemies(guest).keys(),
               "load the opening patrol", 12)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    heading = host.call("mission")["camera"]["heading"]
    for index, shooter in enumerate((guest, guest if debris else host)):
        if debris and index:
            # Shoot the next enemy beside the first falling body. Its collision can
            # take the kill before the second blast reaches the new target.
            position = host.probe()["position"][:3]
            x, y, z = guest.probe()["position"][:3]
            host.move([x + .5, y, z + 1])
            guest.move(position, heading)
            time.sleep(.5)
        equip(shooter, "BG1_RPG", 1)

        def armed():
            player = shooter.call("mission")["player"]
            return (player["weapon"] == "BG1_RPG" and not player["switching"]
                    and shooter.probe().get("weapon_state") == 0)

        shooter.wait(armed, "finish equipping the rocket launcher", 8)
        # A level shot can pass above a crouching enemy and hit the far wall.
        # Aim at the torso while leaving the target's feet on the pavement.
        shooter.look(heading, -.095)
        actors = enemies(host)
        target = max(actors, key=lambda key: actors[key]["position"][2])
        position = shooter.probe()["position"]
        direction = shooter.call("mission")["camera"]["forward"]
        distance = 8 if debris else (7.5, 5)[index]
        point = [position[0] + direction[0] * distance, position[1], position[2] + direction[2] * distance]
        assert host.call("enemy", action="move", slot=actors[target]["slot"], position=point,
                         heading=math.pi)["ok"]
        clients = (host, guest)
        for client in clients:
            client.wait(lambda: target in (live := enemies(client))
                        and math.dist(point, live[target]["position"][:3]) < .15,
                        "position the rocket target", 4)
        time.sleep(.8)  # Let the teleported character's collision proxy settle on both peers.
        before = host.probe(), guest.probe()
        ordnance = {client: launch_counts(client, shooter) for client in clients}
        blocked = link and shooter is guest
        if blocked:
            # The server must first authorize and deliver the launch.
            link.block = "impact"
        shooter.key("Mouse1", .34)
        for client in clients:
            client.wait(lambda: launch_counts(client, shooter)["detonated"] > ordnance[client]["detonated"],
                        f"detonate {shooter.name}'s rocket", 4)
        if blocked:
            assert link.filtered and len(link.impacts) == 1
            assert not in_flight(guest)
            print("Guest retired the rocket with the host reply held back", flush=True)
            link.block = None
        else:
            impact(shooter, clients, ordnance, "rockets")
        actual = launch_counts(shooter, shooter)
        if shooter is guest:
            confirmed = launch_counts(host, guest)
            assert actual["frame"] == confirmed["frame"] and actual["velocity"] == confirmed["velocity"]
            # A later control sample already includes the RPG kick.
            assert abs(confirmed["velocity"][1] / 26 - direction[1]) < .01, confirmed
        location = actual["impact"][:3]
        assert math.dist(location, point) < 1.5, (shooter.name, point, location)
        shooter.wait(lambda: target not in enemies(host) and target not in enemies(guest),
                     "apply rocket damage on both machines", 5)
        time.sleep(.45)
        if link:
            assert len(link.impacts) == (1 if blocked else 2)
            for client in clients:
                single_launch(client, ordnance[client], launch_counts(client, shooter), "rockets")
        after = host.probe(), guest.probe()
        def scores(field):
            return tuple(end[field] - start[field] for start, end in zip(before, after))

        expected = (0, 1) if shooter is guest else (1, 0)
        assert scores("kills") == expected, (shooter.name, scores("kills"))
        category = "collision_kills" if debris and scores("collision_kills")[1] else "explosive_kills"
        assert scores(category) == expected, (shooter.name, category, scores(category))
        print(f"{shooter.name} received the only credit for the rocket ({category})", flush=True)


def pressure(host, guest):
    """Treneska starts with no patrol in sight. Both partners borrow hostile models."""
    for client in (host, guest):
        def partner():
            return next((a for a in client.probe("actors")["actors"] if a["partner"] <= 8), None)

        body = client.wait(partner, "create the stand-in", 5)
        assert body["type"] >= 36
        threats = client.probe("threats", target=body["key"])
        assert not threats["nearest"] and not threats["points"], threats
        formation = client.probe("formation")
        assert formation["normal"] == formation["repaired"] and formation["preserved"], formation
        assert formation["position"] == formation["alone"] == formation["removed"], formation
        assert math.dist(formation["normal"][:3], formation["position"][:3]) > .1, formation
        result = client.probe("saturate")
        assert result["reserved"] > 0 and result["room"] and result["after"] == result["before"] - 1, result
        assert not partner()
        restored = client.wait(partner, "restore a partner after AI pressure", 5)
        assert restored["key"] == body["key"] and client.probe()["control"]
    print("Threat scans, expired formation references and mission spawn priority passed on both copies", flush=True)


def strike_patrol(host, guest, target):
    """Try the open sides of a patrol, then swing from a real contact point."""
    slot = guest.probe("lobby")["slot"]
    for angle in (0, math.pi / 2, math.pi, -math.pi / 2) * 2:
        victim = enemies(host).get(target)
        if not victim:
            return
        # Veblensk can freeze the same patrol on different sides of cover.
        x, y, z = victim["position"][:3]
        guest.move([x - .95 * math.sin(angle), y, z - .95 * math.cos(angle)], angle)
        guest.look(angle, -.23)
        contact = host.probe("locomotion", slot=slot, target=target)
        if contact.get("exposed") and contact["playing"]:
            assert guest.probe("swing")["swing"]
            time.sleep(.48)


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
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    target = max(actors, key=lambda k: (actors[k]["health"], -actors[k]["position"][0]))
    for client in (host, guest):
        threats = client.probe("threats", target=target)
        assert threats["nearest"] == target and threats["points"], threats
    assert math.dist(guest.probe()["position"][:3], actors[target]["position"][:3]) > 10
    assert guest.probe("swing")["swing"]
    time.sleep(.4)
    assert enemies(host)[target]["health"] == actors[target]["health"]
    x, y, z = actors[target]["position"][:3]
    guest.move([x, y, z - 1], math.pi)
    guest.look(math.pi)
    time.sleep(.3)
    assert guest.probe("swing")["swing"]
    time.sleep(.45)
    assert enemies(host)[target]["health"] == actors[target]["health"]
    print(f"Matched {len(actors)} enemies and rejected distant and backward melee", flush=True)
    kills = host.probe()["kills"], guest.probe()["kills"]
    strike_patrol(host, guest, target)
    guest.wait(lambda: target not in enemies(host) and target not in enemies(guest),
               "remove the melee victim on both peers", 3)
    assert host.probe()["control"] and guest.probe()["control"]
    assert (host.probe()["kills"], guest.probe()["kills"]) == (kills[0], kills[1] + 1)
    print("Host accepted a nearby strike and credited the guest once", flush=True)


def delayed_death(host, guest, link, replace):
    """Hold only death traffic while Veblensk recycles an enemy's script key."""
    guest.wait(lambda: len(enemies(host)) >= 3 and enemies(host).keys() == enemies(guest).keys(),
               "agree on the patrol", 15)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    actors = enemies(host)
    target = max(actors, key=lambda key: (actors[key]["health"], -actors[key]["position"][0]))
    initial = host.probe()["kills"], guest.probe()["kills"]
    link.block = "world"
    strike_patrol(host, guest, target)
    assert target not in enemies(host)
    guest.wait(lambda: target not in enemies(guest), "retire the missing victim before its death arrives", 5)
    if replace:
        guest.wait(lambda: target in enemies(host) and target in enemies(guest),
                   "reuse the same spawn on both copies", 8)
    assert link.filtered and (host.probe()["kills"], guest.probe()["kills"]) == initial
    link.block = None
    guest.wait(lambda: guest.probe()["kills"] > initial[1], "credit a victim already removed", 4)
    time.sleep(.8)
    assert (host.probe()["kills"], guest.probe()["kills"]) == (initial[0], initial[1] + 1)
    if replace:
        assert enemies(host)[target]["health"] == enemies(guest)[target]["health"]
        print("Both replacements survived delivery of the previous occupant's death", flush=True)
    print(f"Guest scored once after {link.filtered} blocked world packets", flush=True)


def body_contact(host, guest):
    """Compare native displacement of both players by one soldier on a level street."""
    def opponent():
        # One of the two street patrols can be gone before a slower guest joins.
        replica = enemies(guest)
        return next((a for key, a in enemies(host).items() if key in replica and a["type"] in (36, 37)), None)

    soldier = guest.wait(opponent, "find a living soldier on both copies of Veblensk", 12)
    seat = guest.probe("lobby")["slot"]
    centre = [-68.3, -3.698, 34.15]
    outside = [-71.22, centre[1], centre[2]]

    def place(x):
        assert host.call("enemy", action="move", slot=soldier["slot"],
                         position=[x, centre[1], centre[2]], heading=0.)["ok"]

    def feet(player):
        if player is host:
            return host.probe()["position"][:3]
        sample = host.probe("locomotion", slot=seat)
        assert sample["collider"] and not sample["kinematic"] and sample["speed"] == 0
        return sample["position"]

    for direction in (1, -1):
        results = []
        for player in (host, guest):
            # Vacate both placements before changing sides. Overlapping a new
            # landing would exercise the server's spawn separation instead.
            place(-65.6)
            host.move([-64.98, centre[1], 34.22])
            guest.move(centre if player is guest else outside)
            host.move(centre if player is host else outside)
            guest.wait(lambda: math.dist(feet(guest), guest.probe()["position"][:3]) < .05,
                       "settle the guest before contact", 4)
            before = feet(player)
            assert math.dist(before, centre) < .05, before

            # Only the soldier moves by script. BLACK solves each contact.
            place(centre[0] - 1.2 * direction)
            time.sleep(.2)
            assert math.dist(feet(player), before) < .02
            for step in range(13):
                place(centre[0] + direction * (-.9 + .12 * step))
                time.sleep(.14)
            # The last placement initially overlaps the player. Let the native
            # contact solver reach separation before comparing the end points.
            def separated():
                position = feet(player)
                other = enemies(host)[soldier["key"]]["position"][:3]
                return position if math.dist(position, other) > .78 else None

            settled = host.wait(separated, "resolve the final soldier contact", 2)
            distance = direction * (settled[0] - before[0])
            assert 1.2 < distance < 1.5 and abs(settled[2] - before[2]) < .05, (before, settled)
            guest.wait(lambda: math.dist(feet(guest), guest.probe()["position"][:3]) < .08,
                       "reconcile the guest after contact", 4)
            results.append(distance)
        assert abs(results[0] - results[1]) < .05, results
        print(f"Direction {direction}, same soldier displaced host {results[0]:.3f} m and guest "
              f"{results[1]:.3f} m, guest reconciled", flush=True)


def contact(host, guest):
    """Let an unscripted patrol find, shoot and down a guest while the host stays inside."""
    partner = next(a["slot"] for a in host.probe("actors")["actors"] if a["partner"] == 1)

    def living():
        return {a["slot"]: a for a in host.call("enemies")["actors"] if a["health"] > 0}

    def encounter():
        actors = living()
        allies = {i: a for i, a in actors.items() if i != partner and 29 <= a["type"] <= 31}
        patrol = [a for a in actors.values() if 36 <= a["type"] <= 42 and a["target"] in allies]
        if patrol:
            return allies, min(patrol, key=lambda a: a["position"][0])

    allies, attacker = host.wait(encounter, "engage the allies in the street", 12)
    # Move only the allies under cover. Do not give any enemy a target.
    x, y, z = host.probe()["position"][:3]
    for index, slot in enumerate(allies, 1):
        assert host.call("enemy", action="freeze", slot=slot, enabled=True)["ok"]
        assert host.call("enemy", action="move", slot=slot, position=[x - 1.2 * index, y, z], heading=0.)["ok"]
    assert host.call("enemy", action="ignore", enabled=False)["ok"]
    assert guest.call("player", action="invulnerable", enabled=False)["ok"]
    before = guest.probe()
    a, b = attacker["position"][:3], allies[attacker["target"]]["position"][:3]
    fraction = min(.6, 5 / math.dist(a, b))
    guest.move([u + (v - u) * fraction for u, v in zip(a, b)])
    time.sleep(.35)
    guest.key("Mouse1", .35)

    def engaged():
        return [slot for slot, foe in living().items() if foe["target"] == partner and foe["forced_target"] == -1
                and 36 <= foe["type"] <= 42 and foe["firing"] != "holding fire"]

    slots = host.wait(engaged, "choose the guest without a forced target", 15)
    # A patrol can see the guest over the railing while its rounds hit a post.
    # Step out of cover with normal controls if a full burst fails to connect.
    health, last_hit = before["health"], time.monotonic()

    def under_fire():
        nonlocal health, last_hit
        player = guest.probe()
        if player["health"] < health:
            health, last_hit = player["health"], time.monotonic()
        elif player["state"] not in (2, 3) and player["control"] and time.monotonic() - last_hit >= 4:
            x, _, z = player["position"][:3]
            try:
                guest.look(math.atan2(a[0] - x, a[2] - z))
            except RuntimeError as error:
                # A lethal round can retire the look controller between the two title frames.
                if "invalid view or inactive controller" not in str(error):
                    raise
                fallen = guest.probe()
                if fallen["state"] not in (2, 3):
                    raise
                return fallen
            guest.key("d", .3)
            last_hit = time.monotonic()
        return player

    guest.wait(lambda: under_fire()["health"] < before["health"], "take live fire", 12)
    guest.wait(lambda: under_fire()["state"] in (2, 3), "fall to the patrol", 45)
    guest.logged("multiplayer: downed by server fire", 2)
    assert host.probe()["control"]
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest.wait(lambda: guest.probe()["spectating"] == 0, "watch the surviving host", 8)
    x, y, z = guest.probe()["position"][:3]
    host.move([x + 1.25, y, z])
    time.sleep(.5)
    host.key("f", 3.2)
    guest.wait(lambda: guest.probe()["control"], "resume play after a live rescue", 6)
    revived = guest.probe()
    assert revived["health"] > 0 and revived["state"] == 0 and revived["player"] == before["player"]
    print(f"Enemies {slots} chose guest {partner} and the host revived the guest after lethal fire", flush=True)


def firefight(host, guest):
    """Exercise the guest's hit path in both directions with the actual firing controls."""
    actors = guest.wait(lambda: enemies(host) if enemies(host).keys() == enemies(guest).keys() else {},
                        "synchronize the Veblensk encounter", 15)
    hero = guest.probe()
    x, y, z = hero["position"][:3]
    partner = next(a for a in host.probe("actors")["actors"] if a["partner"] == 1)
    target = max(actors, key=lambda key: actors[key]["position"][2])
    slot = actors[target]["slot"]
    assert host.call("enemy", action="ignore", enabled=False)["ok"]
    assert guest.call("player", action="invulnerable", enabled=False)["ok"]
    assert host.call("enemy", action="move", slot=slot, position=[x, y, z + 4], heading=math.pi)["ok"]
    time.sleep(.6)
    assert host.call("enemy", action="target", slot=slot, target=partner["slot"])["ok"]
    guest.wait(lambda: guest.probe()["health"] < hero["health"], "enemy bullets reaching guest", 12)
    assert guest.call("player", action="invulnerable", enabled=True)["ok"]
    assert host.call("enemy", action="freeze", slot=slot, enabled=True)["ok"]
    assert host.call("enemy", action="ignore", enabled=True)["ok"]

    def synchronized():
        a, b = enemies(host)[target], enemies(guest)[target]
        return a["rounds"] == b["rounds"] and math.dist(a["aim"][:3], b["aim"][:3]) < .01

    guest.wait(synchronized, "settle aim and magazine at the end of the burst", 7)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    print("Enemy hurt the guest, aim and rounds agree", flush=True)

    guest.move([x, y, z])
    time.sleep(.6)
    guest.look(host.call("mission")["camera"]["heading"])
    dx, _, dz = guest.call("mission")["camera"]["forward"][:3]
    point = [x + dx * 3.5, y, z + dz * 3.5]
    assert host.call("enemy", action="move", slot=slot, position=point, heading=math.pi)["ok"]
    wait_for_target(host, guest, target, point)
    aim_at_torso(guest, enemies(guest)[target])
    kills = host.probe()["kills"], guest.probe()["kills"]
    before = guest.probe()["rounds"]
    for _ in range(5):
        guest.key("Mouse1", .25)
        time.sleep(.3)
        if target not in enemies(host):
            break
    guest.wait(lambda: target not in enemies(host) and target not in enemies(guest),
               "guest bullets killing the same host enemy on both peers", 4)
    assert guest.probe()["rounds"] < before
    result = host.probe()["kills"], guest.probe()["kills"]
    assert result == (kills[0], kills[1] + 1), (kills, result)
    print("Guest killed the host enemy with live fire and received sole credit", flush=True)


def isolate_shooter(host, roster, key, cover):
    """Keep one soldier on its native route and clear the allies from its field of fire."""
    for body in roster["actors"]:
        if body["key"] == key or body["partner"] != 15 or body["state"] or body["health"] <= 0:
            continue
        assert host.call("enemy", action="freeze", slot=body["slot"], enabled=True)["ok"]
        if 29 <= body["type"] <= 31:
            home = [cover[0] - .85 * (body["target_id"] + 1), cover[1], cover[2]]
            assert host.call("enemy", action="move", slot=body["slot"], position=home, heading=0.)["ok"]


def watch_shooter(host, guest):
    """Isolate a live patrol member after it fires on a native ally."""
    def firefight_in_progress():
        roster = host.probe("actors", targets=True)
        squad = {a["target_id"]: a for a in roster["actors"] if a["partner"] == 15 and 29 <= a["type"] <= 31}
        live = enemies(guest)
        for actor in roster["actors"]:
            index = actor["selected"]
            if (actor["key"] not in live or actor["state"] or actor["health"] <= 0 or index < 0
                    or not actor["fire"] or actor.get("rounds", 0) < 15):
                continue
            identity, visible, _, distance = actor["targets"][index]
            if identity in squad and visible and 3 < distance < 38:
                return roster, actor, squad[identity]["position"][:3]

    assert host.call("enemy", action="freeze_all", enabled=False)["ok"]
    roster, attacker, post = host.wait(firefight_in_progress, "see the patrol shoot at an ally", 20)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    key = attacker["key"]
    remote = next(a["target_id"] for a in roster["actors"] if a["partner"] == 1)
    local = roster["local_target"]
    assert remote >= 0 and local >= 0 and remote != local
    h = host.probe()["position"][:3]
    g = guest.probe()["position"][:3]

    isolate_shooter(host, roster, key, h)

    def target():
        current = host.probe("actors", targets=True)
        return next(body for body in current["actors"] if body["key"] == key)

    return target, attacker, post, local, remote, h, g


def split_focus(host, guest):
    """Switch while both players remain visible, with no forced target or change of allegiance."""
    target, _, _, local, remote, home, _ = watch_shooter(host, guest)
    # Two open patches in the patrol's field of view, separated laterally
    # so the closer player does not hide the farther one.
    near = [-72.40, -3.698, 33.92]
    far = [-69.34, -3.698, 35.15]
    for closer in (host, guest, host, guest):
        assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
        host.move(home)
        guest.move(near if closer is guest else far)
        host.move(near if closer is host else far)
        time.sleep(.42)
        expected = local if closer is host else remote
        assert host.call("enemy", action="ignore", enabled=False)["ok"]
        assert host.call("enemy", action="freeze_all", enabled=False)["ok"]
        previous = None
        last = None
        seen = 0

        def focused():
            nonlocal previous, last, seen
            current = target()
            rows = current["targets"]
            visible = {i: (score, distance) for i, sight, score, distance in rows if sight}
            selected = rows[current["selected"]][0] if current["selected"] >= 0 else -1
            rounds = current["rounds"]
            shot = previous is not None and previous > rounds
            previous = rounds
            last = (selected, rows, rounds)
            if local not in visible or remote not in visible:
                return False
            seen += 1
            other = remote if expected == local else local
            difference = visible[other][1] - visible[expected][1]
            if difference < 2 or selected != expected or not shot:
                return False
            return difference

        try:
            gap = host.wait(focused, f"fire at {closer.name} with both humans visible", 8)
        except TimeoutError:
            print(f"Expected {expected}, {seen} samples with two visible humans, final target {last}", flush=True)
            raise
        print(f"Both visible, fired at {closer.name} with a {gap:.2f} m advantage", flush=True)


def crowded_focus(host, guests):
    """Admit the last human seat to a soldier's full three-entry threat table."""
    target, _, _, local, _, _, _ = watch_shooter(host, guests[0])
    roster = host.probe("actors", targets=True)
    partners = {a["partner"]: a["target_id"] for a in roster["actors"] if a["partner"] != 15}
    original = {local, partners[1], partners[2]}
    seat = guests[-1].probe("lobby")["slot"]
    assert seat == len(guests)
    newcomer = partners[seat]
    assert len(original) == 3 and newcomer not in original
    # Keep the last guest at spawn while three humans fill the candidate table.
    for player, point in zip((host, *guests[:2]), ((-69.34, 35.15), (-70.45, 35.23), (-71.45, 35.61))):
        player.move([point[0], -3.698, point[1]])
    assert host.call("enemy", action="ignore", enabled=False)["ok"]
    assert host.call("enemy", action="freeze_all", enabled=False)["ok"]
    last = None

    def full():
        nonlocal last
        last = target()["targets"]
        return {i for i, visible, _, _ in last if visible} == original

    try:
        host.wait(full, "see the three original players", 8)
        assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
        guests[-1].move([-72.40, -3.698, 33.92])
        time.sleep(.42)
        assert host.call("enemy", action="freeze_all", enabled=False)["ok"]
        previous = None

        def acquired():
            nonlocal last, previous
            actor = target()
            last = actor["targets"]
            selected = actor["selected"]
            shot = previous is not None and previous > actor["rounds"]
            previous = actor["rounds"]
            if selected < 0 or not shot:
                return False
            identity, visible, _, distance = last[selected]
            return identity == newcomer and visible and distance < 6.5

        host.wait(acquired, f"fire at guest {seat} despite a full target list", 8)
    except TimeoutError:
        print(f"Expected {original} then {newcomer}, final candidates {last}", flush=True)
        raise
    print(f"Soldier tracked {sorted(original)} then admitted and fired at {newcomer} in seat {seat}", flush=True)


def retarget(host, guest):
    """Replace a soldier's visible squad target without overriding its senses, aim or orders."""
    target, attacker, post, local, remote, h, g = watch_shooter(host, guest)
    key = attacker["key"]
    guest.move(post)
    time.sleep(.4)
    assert host.call("enemy", action="ignore", enabled=False)["ok"]
    assert host.call("enemy", action="freeze_all", enabled=False)["ok"]
    turns = ((guest, host, h, remote), (host, guest, g, local))
    for index, (exposed, other, cover, expected) in enumerate(turns * 2):
        if index:
            other.move(cover)
            exposed.move(post)

        def engaging():
            actor = target()
            if actor["selected"] >= 0:
                identity, visible, _, _ = actor["targets"][actor["selected"]]
                if identity == expected and visible:
                    return actor

        start = time.monotonic()
        actor = host.wait(engaging, f"switch to {exposed.name} in the open", 6)
        elapsed = time.monotonic() - start
        before = actor["rounds"]

        def shooting():
            nonlocal before
            current = engaging()
            if not current:
                return False
            fired = current["rounds"] < before
            before = current["rounds"]
            return fired

        host.wait(shooting, "fire on the newly exposed player", 8)
        print(f"Switched to {exposed.name} in {elapsed:.2f}s and fired", flush=True)

    assert host.call("enemy", action="freeze", slot=attacker["slot"], enabled=True)["ok"]
    guest.wait(lambda: target()["rounds"] == enemies(guest)[key]["rounds"]
               and math.dist(target()["aim"][:3], enemies(guest)[key]["aim"][:3]) < .01,
               "replicate the final aim and rounds", 6)


def paused_shots(host, guest):
    """Private menus consume only local input. Only PAUSE GAME stops the team."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    host.look(0, .6)
    guest.look(1.6, .4)

    def live_fire(shooter, viewer):
        baseline = viewer.probe("gunfire")
        before = shooter.probe()["rounds"]
        shooter.key("Mouse1", .42)
        time.sleep(.6)
        fired = before - shooter.probe()["rounds"]
        counts = viewer.probe("gunfire")
        assert 0 < fired == counts["sounds"] - baseline["sounds"] == counts["flashes"] - baseline["flashes"], counts

    def menu(opened, client=guest):
        client.key("Escape")
        client.wait(lambda: (client.call("pages").get("current") == "PauseMenu") == opened, "toggle private menu", 6)
        time.sleep(.6)

    def lock(paused):
        if paused:
            pause_game(host)
        else:
            host.key("Escape")
        for peer in (host, guest):
            peer.wait(lambda: bool(peer.probe()["paused"]) == paused, f"host pause {paused}", 6)
        time.sleep(.55)

    for viewer, shooter in ((host, guest), (guest, host)):
        menu(True, viewer)
        before = viewer.probe()
        live_fire(shooter, viewer)
        viewer.key("w", .55)
        after = viewer.probe()
        assert not after["paused"] and after["world_time"] > before["world_time"] + .5
        assert math.dist(after["position"][:3], before["position"][:3]) < .05
        assert viewer.call("pages").get("current") == "PauseMenu"
        menu(False, viewer)
        print(f"{viewer.name} menu stayed live, relayed shots and blocked movement", flush=True)
    for nested in (False, True):
        if nested:
            menu(True)
        lock(True)
        start = [c.probe() for c in (host, guest)]
        baseline = host.probe("gunfire")
        if not nested:
            menu(True)
        press(guest, "Up", "Up", "Up", "Return")
        guest.wait(lambda: guest.call("pages").get("current") == "PauseMenuOptionXbox", "open options under host lock", 6)
        time.sleep(.7)
        if not nested:
            guest.key("Escape")
            guest.wait(lambda: guest.call("pages").get("current") == "PauseMenu", "leave options", 6)
            time.sleep(.6)
            menu(False)
        guest.key("w", .4)
        if not nested:
            guest.key("Mouse1", .36)
        time.sleep(.4)
        for client, previous in zip((host, guest), start):
            now = client.probe()
            assert now["paused"] and now["world_time"] == previous["world_time"], now
            assert now["rounds"] == previous["rounds"]
            assert math.dist(now["position"][:3], previous["position"][:3]) < .05
        lock(False)
        assert host.probe("gunfire") == baseline
        if nested:
            assert guest.call("pages").get("current") == "PauseMenuOptionXbox"
            live_fire(host, guest)
            guest.key("Escape")
            guest.wait(lambda: guest.call("pages").get("current") == "PauseMenu", "return to a live private menu", 6)
            time.sleep(.6)
            menu(False)
        live_fire(guest, host)
        print(f"Host lock held, resume restored live fire, prior menu {nested}", flush=True)


def equipment_sounds(host, guest):
    """Compare the actual view-rig lookups to accepted positional voices on the other machine."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    for owner, observer, tag, rounds, count in (
            (guest, host, "M16", 15, 4), (guest, host, "AK1", 18, 5),
            (guest, host, "SHG", 4, 4), (guest, host, "RM1", 4, 12),
            (host, guest, "GK1", 4, 3)):
        equip(owner, "BG1_" + tag, rounds)
        owner.wait(lambda: not owner.call("mission")["player"].get("switching", True),
                   "finish weapon selection", 7)
        owner.wait(lambda: owner.probe("weapon_pose")["name"].endswith("_S_001"),
                   "finish drawing " + tag, 6)
        if tag in ("SHG", "RM1"):
            # Exercise the repeating insert action and both closing mechanisms.
            owner.key("Mouse1", .18)
            owner.wait(lambda: owner.probe()["rounds"] < rounds, "fire a shell")
            owner.wait(lambda: owner.probe()["animation"] == 0, "finish cycling the pump", 5)
        time.sleep(.35)
        initial = owner.probe("foley")
        remote = observer.probe("foley")
        owner.key("r")
        owner.wait(lambda: owner.probe()["animation"] == 10, "start reloading " + tag, 4)
        owner.wait(lambda: owner.probe()["animation"] == 0, "finish reloading " + tag, 10)
        time.sleep(.35)
        local = [entry for entry in owner.probe("foley")["sounds"]
                 if entry[0] >= initial["count"] and entry[4]]
        assert len(local) == count and all(entry[5] for entry in local), (tag, local)
        names = [entry[1] for entry in local]
        received = [entry for entry in observer.probe("foley")["sounds"]
                    if entry[0] >= remote["count"] and not entry[4] and entry[1] in names]
        assert [entry[1] for entry in received] == names and all(entry[5] for entry in received), (tag, names, received)
        origin = owner.probe()["position"][:3]
        for source, target in zip(local, received):
            assert abs((source[2] - initial["time"]) - (target[2] - remote["time"])) < .22, (tag, source, target)
            x, y, z = target[3]
            assert math.dist((x, z), (origin[0], origin[2])) < .2 and .8 < y - origin[1] < 1.65, (tag, target, origin)
        print(f"{owner.name} {tag}: all {count} cues accepted once at the partner", flush=True)


def recoil(host, guest):
    """Measure the guest's muzzle and the observed barrel through a real burst and recovery."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    hx, _, hz = host.probe()["position"][:3]
    gx, _, gz = guest.probe()["position"][:3]
    angle = math.atan2(gx - hx, gz - hz)
    host.look(angle, -.16)
    guest.look(math.remainder(angle + math.pi * .5, math.tau))
    slot = guest.probe("lobby")["slot"]

    def partner():
        return next(a for a in host.probe("actors", joints=True)["actors"] if a["partner"] == slot)

    def elevation(frame):
        return math.degrees(math.asin(frame[2][1]))

    def head_mount(draw):
        # The soldier on this mission wears glasses. Compare the eyewear in
        # skull space so a change in aim cannot be hidden by the actor's root.
        head = draw["joints"][16]
        glasses = min(draw["equipment"], key=lambda frame: math.dist(frame[3][:3], head[3][:3]))
        delta = [a - b for a, b in zip(glasses[3][:3], head[3][:3])]
        assert .02 < math.hypot(*delta) < .23, delta
        return [sum(a * b for a, b in zip(axis[:3], vector))
                for axis in head[:3] for vector in (*glasses[:3], delta)]

    def record(sample, until):
        # A probe waits for its own game's next frame. Making the faster
        # observer wait for the shooter here can skip an entire recoil peak.
        rows = []
        while time.monotonic() < until:
            tick = time.monotonic()
            gun, eye = sample()
            rows.append((time.monotonic(), elevation(gun), elevation(eye)))
            time.sleep(max(0, tick + .015 - time.monotonic()))
        return rows

    def shooter():
        shot = guest.probe("weapon_pose")
        return shot["world"], shot["eye"]

    mount = None

    def observer():
        nonlocal mount
        draw = partner()
        assert draw["posed"] and draw["requests"] == before
        current = head_mount(draw)
        if mount is None:
            mount = current
        assert math.dist(mount, current) < .003, (tag, mount, current)
        return draw["socket"], draw["eye"]

    for tag, rounds in (("AK1", 25), ("GK1", 9)):
        name = "BG1_" + tag
        equip(guest, name, rounds)
        host.wait(lambda: partner().get("drawn") == name and partner()["posed"], "draw " + name, 8)
        guest.wait(lambda: guest.probe("weapon_pose")["name"].endswith("_S_001"), "idle " + name, 7)
        with guest.holding("Mouse3"), ThreadPoolExecutor(max_workers=2) as pool:
            time.sleep(.95)
            before = partner()["requests"]
            start = time.monotonic()
            local_frames = pool.submit(record, shooter, start + 1.75)
            remote_frames = pool.submit(record, observer, start + 1.75)
            time.sleep(.2)
            guest.key("Mouse1", .6)
            source, observed = local_frames.result(), remote_frames.result()
            assert guest.probe("weapon_pose")["rounds"] < rounds

        # Compare travel at each display's native cadence. Align the two
        # timelines only to measure correlation and presentation delay.
        def span(rows, column):
            values = [row[column] for row in rows]
            return max(values) - min(values)

        local, remote = span(source, 1), span(observed, 1)
        assert local > .5 and .8 * local < remote < 1.25 * local, (tag, local, remote)
        samples = [(tick, value) for tick, value, _ in source if tick < start + 1.5]
        angles = [angle for _, angle in samples]

        def correlation(lag):
            aligned = [min(observed, key=lambda row: abs(row[0] - tick - lag))[1] for tick, _ in samples]
            return statistics.correlation(angles, aligned)

        match, delay = max((correlation(lag / 1000), lag) for lag in range(0, 201, 5))
        assert match > .72, (tag, match, delay)
        assert span(observed, 2) <= span(source, 2) + .25, (tag, span(source, 2), span(observed, 2))
        print(f"{tag} travel {local:.2f}/{remote:.2f} deg, correlation {match:.3f} at {delay} ms", flush=True)


def grip_loss(host, guest, link):
    """Drop only the live arms and leave authoritative actions and positions intact."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    hx, _, hz = host.probe()["position"][:3]
    gx, _, gz = guest.probe()["position"][:3]
    bearing = math.atan2(gx - hx, gz - hz)
    host.look(bearing, -.18)
    guest.look(math.remainder(bearing + math.pi * .5, math.tau))
    equip(guest, "BG1_AK1", 18)

    def partner():
        return next(a for a in host.probe("actors", joints=True)["actors"] if a["partner"] == 1)

    host.wait(lambda: partner().get("drawn") == "BG1_AK1" and partner()["posed"], "arm partner", 10)
    guest.wait(lambda: not guest.call("mission")["player"].get("switching", True), "finish equip", 8)
    before = partner()
    link.block = "arms"
    try:
        time.sleep(.4)
        ready = partner()
        assert ready["posed"] and link.filtered
        with guest.holding("Mouse1"):
            guest.wait(lambda: guest.probe()["animation"] == 11, "fire with arm loss", 4)
            time.sleep(.3)
            shot = partner()
            assert shot["posed"] and shot["requests"] == before["requests"]
        guest.wait(lambda: guest.probe()["animation"] == 0, "release the trigger", 4)
        time.sleep(.35)
        guest.key("r")
        guest.wait(lambda: guest.probe()["animation"] == 10, "reload with arm loss", 5)
        time.sleep(.28)
        load = partner()
        assert load["posed"] and load["requests"] == before["requests"]
    finally:
        link.block = None
    host.wait(lambda: partner()["posed"] and "magazine" in partner(), "resume the live reload", 4)
    guest.wait(lambda: guest.probe()["animation"] == 0, "finish reloading", 8)
    with guest.holding("Mouse3"):
        guest.wait(lambda: guest.probe("weapon_pose")["aiming"], "aim after packet loss", 4)
        host.wait(lambda: partner()["socket"][3][1] > ready["socket"][3][1] + .055, "raise stock", 4)
    print("The partner kept the weapon through arm loss, resumed reload and aimed", flush=True)


def gestures(host, guest):
    """Check what reaches BLACK's weapon rig, including return to idle and visual-only replay."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]

    def partner():
        return next((a for a in host.probe("actors", joints=True)["actors"] if a["partner"] == 1), None)

    hx, _, hz = host.probe()["position"][:3]
    gx, _, gz = guest.probe()["position"][:3]
    bearing = math.atan2(gx - hx, gz - hz)
    host.look(bearing, -.18)
    guest.look(math.remainder(bearing + math.pi * .5, math.tau))
    equip(guest, "BG1_AK1", 18)
    host.wait(lambda: (partner() or {}).get("drawn") == "BG1_AK1" and partner()["posed"],
              "raise the guest's AK on both rigs", 12)
    rounds = partner()["rounds"]
    magazine = guest.probe()["rounds"]
    assert rounds and magazine
    assert guest.probe("rewards")["ammo"][7], "gestures needs a mission with grenades"
    with ThreadPoolExecutor(max_workers=1) as pool:
        for key, expected in (("Mouse1", 11), ("r", 10), ("v", 20), ("g", 18)):
            guest.wait(lambda: guest.probe()["animation"] == partner()["animation"] == 0,
                       "return both weapons to idle", 8)
            time.sleep(.5)
            initial = partner()
            before = initial["requests"]
            press = pool.submit(guest.key, key, .45 if key == "Mouse1" else .16)
            guest.wait(lambda: guest.probe()["animation"] == expected, f"start {key} locally", 4)
            if key in ("Mouse1", "r"):
                def acted():
                    draw = partner()
                    if not draw.get("posed"):
                        return False
                    if key == "r":
                        return ("magazine" in draw and
                                math.dist(draw["magazine"][:3], draw["socket"][3][:3]) > .10 and
                                math.dist(draw["joints"][10][3][:3], initial["joints"][10][3][:3]) > .10)
                    return (math.dist(draw["socket"][2][:3], initial["socket"][2][:3]) > .009 or
                            math.dist(draw["joints"][14][3][:3], initial["joints"][14][3][:3]) > .009)
                host.wait(acted, f"observe the actual weapon motion during {key}", 4)
            else:
                host.wait(lambda: partner()["gesture"] == expected and partner()["requests"] > before,
                          f"observe native {key} request on partner", 4)
            press.result()
            guest.wait(lambda: guest.probe()["animation"] == partner()["animation"] == 0,
                       f"finish {key}", 8)
            sample = partner()
            # An extra AI fire/reload clip would move the soldier's
            # chest independently of the first-person arms.
            if key in ("Mouse1", "r"):
                assert sample["requests"] == before, (key, before, sample["requests"])
                host.wait(lambda: "magazine" not in partner(), "seat the magazine", 2)
            else:
                assert sample["requests"] - before == 1, (key, before, sample)
            assert sample["rounds"] == rounds
            remaining = guest.probe()["rounds"]
            if key == "Mouse1":
                assert remaining < magazine, (key, magazine, remaining)
            elif key == "r":
                assert remaining > magazine, (key, magazine, remaining)
            else:
                assert remaining == magazine, (key, magazine, remaining)
            magazine = remaining
            print(f"Both rigs played {key}, remote magazine unchanged at {rounds}", flush=True)


def gunfire(host, guest, ally):
    """Count accepted world effects, claimed partner voices and AI notices on three titles."""
    party = host, guest, ally
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    for client in party:
        client.wait(lambda: sum(a["partner"] != 15 for a in client.probe("actors")["actors"]) == 2,
                    "wait for both third-person bodies", 10)
    for shooter in party:
        baseline = {c: c.probe("gunfire") for c in party}
        before = shooter.probe()["rounds"]
        shooter.key("Mouse1", .48)
        shots = before - shooter.probe()["rounds"]
        assert 0 < shots < 20, (shooter.name, shots)
        time.sleep(.7)
        for client in party:
            result = client.probe("gunfire")
            delta = {name: value - baseline[client][name] for name, value in result.items()}
            expected = 0 if client is shooter else shots
            assert delta["sounds"] == expected, (client.name, delta, shots)
            assert delta["flashes"] == expected, (client.name, delta, shots)
            assert delta["noises"] == (expected if client is host else 0), (client.name, delta, shots)
            # A shot against a wall may have no positive-length tracer.
            if shooter is host and client is not shooter:
                assert delta["tracers"] > 0, (client.name, delta)
        print(f"{shooter.name} fired {shots} shots, both partner queues accepted the flashes and sound calls", flush=True)

    # A locally injected weapon must never reach the authoritative bullet pool.
    assert guest.call("player", action="weapon", weapon="BG1_MGN", rounds=6)["ok"]
    guest.wait(lambda: guest.call("mission")["player"].get("weapon") == "BG1_MGN"
               and not guest.call("mission")["player"].get("switching", True)
               and guest.probe()["animation"] == 0 and guest.probe().get("weapon_state") == 0,
               "raise test revolver", 8)
    guest.look(guest.call("mission")["camera"]["heading"], .65)
    time.sleep(.6)
    slot = guest.probe("lobby")["slot"]
    weapon = guest.probe("rewards")["weapon"]
    before = {client: client.probe("gunfire") for client in (host, ally)}
    stock = host.probe("balance", slot=slot)["slots"]
    assert all(gun[0] != weapon for gun in stock)
    assert not guest.probe()["can_predict"]
    guest.key("Mouse1", .27)
    assert guest.probe()["rounds"] == 6 and not guest.probe()["animation"]
    # Exercise server rejection independently of the local prediction gate.
    assert guest.probe("trigger", weapon=weapon)["sent"]
    guest.wait(lambda: guest.probe()["confirmed"], "resolve the unissued trigger", 3)
    assert host.probe("balance", slot=slot)["slots"] == stock
    for client in (host, ally):
        after = client.probe("gunfire")
        for field in ("sounds", "flashes"):
            assert after[field] == before[client][field], (client.name, after)

    assert host.probe("issue", slot=slot, weapon=weapon, rounds=5)["ok"]
    guest.wait(lambda: guest.probe()["can_predict"] and guest.probe()["rounds"] == 5,
               "receive the issued magazine", 3)
    guest.key("Mouse1", .27)
    guest.wait(lambda: guest.probe()["rounds"] == 4, "fire the issued revolver", 3)
    time.sleep(1)
    assert [weapon, 4, 0] in host.probe("balance", slot=slot)["slots"]
    for client in (host, ally):
        after = client.probe("gunfire")
        for field in ("sounds", "flashes"):
            assert after[field] - before[client][field] == 1, (client.name, after)
    print("Server rejected guest-only equipment and relayed one shot after issuing the weapon", flush=True)


WEAPONS = ("PST", "GK1", "MGN", "SHG", "RM1", "SMG", "SM3", "MP1", "P90", "ASR",
           "AK1", "M16", "BNS", "HVY", "SNR", "RPG", "GRL")


def loadouts(host, guest):
    """Cross the mission's model dictionaries on a real weapon switch, then switch back."""
    def model():
        return next((actor.get("model", 0) for actor in host.probe("actors")["actors"]
                     if actor["partner"] == 1), 0)

    def equipped():
        player = guest.call("mission").get("player", {})
        return player.get("weapon") == name and not player.get("switching", True)

    models = {}
    initial = model()
    assert initial
    hx, _, hz = host.probe()["position"][:3]
    gx, _, gz = guest.probe()["position"][:3]
    host.look(math.atan2(gx - hx, gz - hz), -.14)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    for tag in WEAPONS:
        name = "BG1_" + tag
        previous = model()
        rounds = 1 if tag in ("RPG", "GRL") else 10
        equip(guest, name, rounds)
        guest.wait(equipped, f"equip {name}", 8)
        host.wait(lambda: model() and model() != previous, f"change partner model to {name}", 4)
        time.sleep(.3)
        observed = model()
        assert observed and observed not in models, (name, models.get(observed))
        partner = next(a for a in host.probe("actors", materials=True)["actors"] if a["partner"] == 1)
        assert partner.get("held") == name and partner.get("claimed"), (name, partner)
        textures = partner.get("textures", [])
        assert textures and len(textures) == partner.get("details"), (name, partner)
        assert all(pointer and (kind & 0x70000) == 0x40000 and data and fmt
                   for pointer, kind, data, fmt in textures), (name, textures)

        def grip():
            draw = next(a for a in host.probe("actors", joints=True)["actors"] if a["partner"] == 1)
            if draw.get("drawn") != name or not draw["posed"]:
                return False
            first = guest.probe("weapon_pose")
            if not first.get("world") or first["action"]:
                return False
            # The near-camera model points inward. The world weapon must aim
            # along the actual camera even for the angled scope on the WA2000.
            if math.dist(draw["basis"][2], draw["socket"][2][:3]) > .055:
                return False
            bones = draw["joints"]
            for shoulder in (8, 12):
                arm = [bones[joint][3][:3] for joint in range(shoulder, shoulder + 3)]
                if not (.315 < math.dist(*arm[:2]) < .34 and .24 < math.dist(*arm[1:]) < .265):
                    return False
            if tag in ("PST", "GK1", "MGN"):
                return .07 < draw["grip"] < .14
            return .10 < draw["grip"] < .62

        host.wait(grip, f"draw {name} with the correct support hand", 4)
        models[observed] = name
    print(f"Verified {len(models)} distinct weapons, barrel alignment, grip and arm lengths", flush=True)


def suppressors(host, guest):
    """Toggle the real guest attachment and the AI gun independently of the squad flag."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]

    def actors(client):
        return client.probe("actors")["actors"]

    def partner():
        return next(a for a in actors(host) if a["partner"] == 1)

    def heard(actor, before, quiet):
        host.wait(lambda: actor().get("audible", 0) > before, "positional report", 5)
        report = actor()
        assert report["quiet"] == quiet, report
        time.sleep(.45)

    for quiet in (True, False, True):
        if guest.probe()["suppressed"] != quiet:
            guest.key("t", .14)
        guest.wait(lambda: guest.probe()["suppressed"] == quiet and guest.probe()["animation"] == 0
                   and partner()["suppressed"] == quiet, "fit or remove suppressor", 7)
        time.sleep(.4)
        before = partner()["audible"]
        guest.key("Mouse1", .12)
        heard(partner, before, quiet)

    shared = {a["key"] for a in actors(guest) if a.get("held") and a["partner"] == 15}
    enemy = next(a for a in actors(host) if a["key"] in shared and a["type"] >= 36 and a.get("held"))
    key = enemy["key"]

    def npc():
        return next(a for a in actors(host) if a["key"] == key)

    x, y, z = host.probe()["position"][:3]
    assert host.call("enemy", action="move", slot=enemy["slot"], position=[x - 1.05, y, z + .5], heading=0)["ok"]
    assert host.probe("arm", target=key, weapon="BG1_GK1")["armed"]
    time.sleep(.8)
    for quiet in (False, True, False):
        before = npc()["audible"]
        assert host.probe("report", target=key, suppressed=quiet)["fired"]
        heard(npc, before, quiet)
        guest.wait(lambda: any(a["key"] == key and a.get("suppressed") == quiet for a in actors(guest)),
                   "mirror enemy attachment", 5)
    print("Verified independent guest and enemy suppressors at positional playback", flush=True)


def switch_recovery(host, guest):
    """Switch launchers during recoil and check both sides of the server's firing interval."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    hx, _, hz = host.probe()["position"][:3]
    gx, _, gz = guest.probe()["position"][:3]
    host.look(math.atan2(gx - hx, gz - hz), -.15)
    guest.look(math.remainder(host.call("mission")["camera"]["heading"] + 1.5, math.tau), .65)

    def partner():
        return next(a for a in host.probe("actors")["actors"] if a["partner"] == 1)

    def draw(name):
        equip(guest, name, 1)
        guest.wait(lambda: not guest.call("mission")["player"].get("switching", True)
                   and partner()["held"] == name and not guest.probe()["animation"], f"raise {name}", 8)
        return guest.probe("rewards")["weapon"]

    def loaded():
        return next(rounds for weapon, rounds, _ in host.probe("balance", slot=1)["slots"] if weapon == launcher)

    draw("BG1_RPG")
    guest.wait(lambda: guest.probe()["can_predict"], "receive initial firing permission", 3)
    before = launch_counts(host, guest)
    guest.key("Mouse1", .22)
    host.wait(lambda: launch_counts(host, guest)["rockets"] == before["rockets"] + 1, "fire the rocket", 3)
    launcher = draw("BG1_GRL")
    count = partner()["attempted"]
    reports = host.probe("gunfire")["sounds"]
    assert not host.probe("balance", slot=1)["ready"]
    assert not guest.probe()["can_predict"]
    with guest.holding("Mouse1"):
        time.sleep(.12)
        state = guest.probe()
        assert not state["animation"] and state["rounds"] == 1 and not state["can_predict"], state
    host.wait(lambda: host.probe("balance", slot=1)["ready"], "finish rocket recovery", 6)
    guest.wait(lambda: guest.probe()["can_predict"], "release the guest trigger", 3)
    assert loaded() == guest.probe()["rounds"] == 1
    assert partner()["attempted"] == count and host.probe("gunfire")["sounds"] == reports
    assert launch_counts(host, guest)["launcher"] == before["launcher"]
    guest.key("Mouse1", .31)
    host.wait(lambda: launch_counts(host, guest)["launcher"] == before["launcher"] + 1, "launch once", 3)
    assert loaded() == guest.probe()["rounds"] == 0
    assert partner()["attempted"] == count + 1 and host.probe("gunfire")["sounds"] == reports + 1
    print("Both launchers fired once. The early trigger spent no round and produced no animation or sound.", flush=True)


def voices(host, guest, squad):
    """Require a successful positional play on each weapon, including imported sound banks."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]

    def actors():
        return host.probe("actors")["actors"]

    def partner():
        return next(a for a in actors() if a["partner"] == 1)

    def check(get, prior, name):
        # A native burst may start a loop and play a separate tail. Count rounds
        # at the weapon and check actual accepted samples at the sound channel.
        def played():
            actor = get()
            return actor if actor["audible"] > prior["audible"] else None

        result = host.wait(played, f"play a positional sample from {name}", 3)
        assert result["held"] == result["voice_weapon"] == name and result["claimed"], result
        assert result["sample"] and result["gain"] > 0, result
        assert result["attempted"] - prior["attempted"] == result["audible"] - prior["audible"], result

    if not squad:
        hx, _, hz = host.probe()["position"][:3]
        gx, _, gz = guest.probe()["position"][:3]
        host.look(math.atan2(gx - hx, gz - hz), -.15)
        guest.look(math.remainder(host.call("mission")["camera"]["heading"] + 1.5, math.tau), .65)
        for tag in WEAPONS:
            name = "BG1_" + tag
            rounds = 1 if tag in ("RPG", "GRL") else 10
            equip(guest, name, rounds)

            def equipped():
                player = guest.call("mission").get("player", {})
                return (player.get("weapon") == name and not player.get("switching", True)
                        and partner().get("held") == name and guest.probe()["animation"] == 0)

            guest.wait(equipped, f"finish raising {name}", 8)
            host.wait(lambda: host.probe("balance", slot=1)["ready"], f"recover before firing {name}", 6)
            time.sleep(.45)
            before = guest.probe()["rounds"]
            prior = partner()
            reports = host.probe("gunfire")["sounds"]
            guest.key("Mouse1", .32)
            time.sleep(.5)
            fired = before - guest.probe()["rounds"]
            assert fired > 0, (name, before, guest.probe()["rounds"])
            check(partner, prior, name)
            assert host.probe("gunfire")["sounds"] - reports == fired, name
            print(f"Partner {name} played {fired} round(s)", flush=True)

    shared = {a["key"] for a in guest.probe("actors")["actors"] if a.get("held") and a["partner"] == 15}
    actor = next(a for a in actors() if a["key"] in shared and (a["type"] < 36) == squad and a.get("held"))
    key = actor["key"]

    def npc():
        return next(a for a in actors() if a["key"] == key)

    # Use a nearby, stationary character. Keep AI firing decisions separate from voice selection.
    x, y, z = host.probe()["position"][:3]
    assert host.call("enemy", action="move", slot=actor["slot"], position=[x - 1.05, y, z + .5], heading=0)["ok"]
    for tag in WEAPONS:
        name = "BG1_" + tag
        assert host.probe("arm", target=key, weapon=name)["armed"], name

        def equipped_npc():
            return next((a for a in guest.probe("actors")["actors"] if a["key"] == key and a.get("held") == name), None)

        remote = guest.wait(equipped_npc, f"mirror {name} on the guest", 6)
        assert remote.get("model") and remote.get("claimed") and remote.get("voice_weapon") == name, remote
        time.sleep(.32)
        prior = npc()
        assert host.probe("report", target=key)["fired"], name
        check(npc, prior, name)
        time.sleep(.55)
    print(f"Verified {len(WEAPONS)} {'squad' if squad else 'enemy'} weapon voices", flush=True)
