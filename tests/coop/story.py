"""Run the campaign's actual primary objectives without forcing victory."""

from concurrent.futures import ThreadPoolExecutor
import math
import time

from combat import aim_at_torso, enemies
from lobby import discover, host_room, join_by_port, press
from party import PlayerDown
from progression import final_counts, finish, page, street
from travel import LEVELS, centre, travel, triggers


def black_ops(host, guest):
    """Split all eight Veblensk secondaries before the guest reaches the final street."""
    for client in (host, guest):
        assert client.probe("rewards")["difficulty"] == 3

    # Three intel files, the recon pickup and a weapon that requires Interact.
    items = (
        (guest, 0x72AE2D2C5039ACEA, (-180.118, -1.236, 47.132), 4, 1),
        (host, 0x72AE2D2C5039ACEC, (-94.045, -.681, 10.492), 4, 2),
        (guest, 0x72AE2D2C5039B1BC, (-90.121, .288, 20.789), 4, 3),
        (host, 0x72AE2D2C5039B1E8, (-52.515, -3.626, 23.864), 5, 1),
        (guest, 0x72AE2D2C5039B1EA, (-51.746, -.413, 21.86), 6, 1),
    )
    for player, key, position, category, count in items:
        start = player.probe()["position"][:3]
        assert key in player.probe("objectives")["items"]
        player.move(position)
        if category == 6:
            time.sleep(.7)
            player.key("f", 1.1)
        for client in (host, guest):
            client.wait(lambda: client.probe("objectives")["counts"][category] == count,
                        f"credit pickup {key:x}", 6)
        player.move(start)
        time.sleep(.5)

    targets = (0x90CD810C67117800, 0x90CD810C67127200, 0x90CD810C67136C00)
    for count, key in enumerate(targets, 1):
        source, observer = (guest, host) if count % 2 else (host, guest)
        destroy(source, observer, 1, key, 1)
        for client in (host, guest):
            client.wait(lambda: client.probe("objectives")["counts"][3] == count,
                        f"credit destroyed target {key:x}", 6)
    for client in (host, guest):
        assert client.probe("objectives")["counts"] == [0, 0, 0, 3, 3, 1, 1, 0]
    print("Shared all eight Veblensk secondaries on Black Ops", flush=True)
    street(host, guest, False)


def select_mission(host, index):
    """Choose by campaign order regardless of the profile's last mission."""
    host.wait(lambda: page(host) == "MissionModeSelect", "open the mission list")
    time.sleep(2.6)
    press(host, *(["Up"] * 7 + ["Down"] * index))
    time.sleep(.7)
    press(host, "Return")


def launch_easy(host, level):
    """Confirm the host's difficulty and skip the opening film."""
    host.wait(lambda: page(host) == "Difficulty", "select difficulty")
    time.sleep(2.5)
    for _ in range(5):
        if host.probe("lobby")["difficulty"] == "easy":
            break
        press(host, "Up")
        time.sleep(.25)
    assert host.probe("lobby")["difficulty"] == "easy"
    press(host, "Return")

    def started():
        if page(host) == "FMVPlayer":
            press(host, "Return")
            time.sleep(.6)
        return host.probe("rewards").get("level") == level

    host.wait(started, f"start level {level} from the menu")
    assert host.call("player", action="invulnerable", enabled=True)["ok"]
    assert host.call("enemy", action="ignore", enabled=True)["ok"]


def start_easy(host, guest, level, ready):
    """Wait for a single guest load with matching mission, unit and difficulty."""
    loads = guest.lines().count("multiplayer: restored ")
    launch_easy(host, level)
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") > loads,
               f"follow the host into level {level}", 55)
    assert guest.call("player", action="invulnerable", enabled=True)["ok"]
    ready(host, guest)
    for slot, client in enumerate((host, guest)):
        state = client.probe("rewards")
        assert (state["level"], state["difficulty"], state["unit"]) == (level, 0, 1)
        assert (state["members"], state["slot"]) == (3, slot)
    return loads + 1


def first_run(party, ready):
    """Start with two empty disks and finish Veblensk before either operator exists."""
    party.profiles = party.root / "empty"
    party.profiles.mkdir()
    host = party.add("Host", host=True, lobby=True)
    guest = party.add("Guest", lobby=True)
    # Both first-time players must watch the original opening credits.
    with ThreadPoolExecutor(max_workers=2) as pool:
        pending = [pool.submit(client.boot, 230) for client in (host, guest)]
        for job in pending:
            job.result()
    for client in (host, guest):
        assert page(client).lower() == "blacktitlemenu2"
        assert not any((client.root / "storage").rglob("Profile"))
    host_room(host, party.port)
    join_by_port(guest, party.port)
    print("Two new players met by direct address on a custom port", flush=True)
    press(host, "Return")
    start_easy(host, guest, 0, ready)
    street(host, guest, False)
    for client in (guest, host):
        client.close()
    for client in (host, guest):
        party.profiles = client.root / "storage"
        profiles = list(party.profiles.rglob("Profile"))
        assert len(profiles) == 1 and profiles[0].stat().st_size
        restored = party.add(client.name, lobby=True)
        restored.boot()
        assert page(restored).lower() == "blacktitlemenu"
        time.sleep(2)
        press(restored, "Return")
        restored.wait(lambda: page(restored) == "MissionModeSelect", "continue on the new profile")
        restored.close()
        print(f"{client.name} continued from a separate first save", flush=True)


def campaign(party, ready, link=None):
    """Complete all eight missions in one room through the actual selector."""
    if link:
        host = party.add("Host", host=True, lobby=True)
        host_room(host, party.port)
        guest = party.add("Guest", lobby=True)
        join_by_port(guest, link.port)
    else:
        host, guest = discover(party)
    press(host, "Return")
    for mission, level in enumerate((0, 1, 5, 3, 4, 6, 7, 8)):
        select_mission(host, mission)
        loads = start_easy(host, guest, level, ready)
        story(host, guest, level)
        assert guest.lines().count("multiplayer: restored ") == loads
        print(f"Saved mission {mission + 1}/8 in the same room", flush=True)
        if link:
            assert link.dropped and link.duplicates
            print(f"Packets so far: {link.dropped} dropped, {link.duplicates} duplicated", flush=True)


def visit(host, guest, key):
    """Enter from the guest and require the host to execute the same one-shot."""
    for client in (host, guest):
        client.wait(lambda: triggers(client, True).get(key, {}).get("armed"),
                    f"enable the mission trigger {key:x}", 12)
    guest.move(centre(triggers(guest, True)[key]), script=key)
    for client in (host, guest):
        client.wait(lambda: not triggers(client, True)[key]["armed"], f"execute the trigger {key:x}", 6)


def destroy(source, observer, unit, key, hits):
    """Exercise both copies of the damage hook. Only the server may commit a change."""
    def pieces(client):
        props = client.probe("props", unit=unit, target=key, part=256)["props"]
        return [(p["part"], p["state"]) for p in props if p["damageable"]]

    current = pieces(source)
    assert current and current == pieces(observer), (key, current, pieces(observer))
    for _ in range(hits):
        server, replica = (source, observer) if source.host else (observer, source)
        if not source.host:
            # A direct client-side break has no corresponding shot in the simulation.
            rejected = source.probe("break", unit=unit, target=key, part=current[0][0])
            assert rejected.get("broken") == key and pieces(replica) == pieces(server) == current
        result = server.probe("break", unit=unit, target=key, part=current[0][0])
        assert result.get("broken") == key, result
        server.wait(lambda: pieces(server) != current, f"damage {key:x}", 4)
        current = pieces(server)
        replica.wait(lambda: pieces(replica) == current, f"share {key:x} state {current}", 4)
    assert not current, (key, current)


def rescue_defender(host, guest):
    """Use the host's interact action when live fire downs the guest between attacks."""
    slot = guest.probe("lobby")["slot"]
    assert host.probe("locomotion", slot=slot)["down"]
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest.wait(lambda: guest.probe()["spectating"] == 0, "spectate the host at the defence", 8)
    origin = host.probe()["position"][:3]
    # The spectating camera can be well away from the body. Approach the
    # confirmed position, and try the other side if the wall blocks a landing.
    for offset in (1.25, -1.25):
        x, y, z = host.probe("locomotion", slot=slot)["position"]
        host.move([x + offset, y, z])
        time.sleep(.5)
        host.key("f", 3.2)
        if not host.probe("locomotion", slot=slot)["down"]:
            break
    guest.wait(lambda: guest.probe()["control"], "rejoin the defence after rescue", 6)
    assert not host.probe("locomotion", slot=slot)["down"]
    host.move(origin)
    assert host.call("enemy", action="freeze_all", enabled=False)["ok"]
    print("Host revived the fallen guest during the Treneska defence", flush=True)


def hold_attack(host):
    """Hold deployed soldiers past the old 20-second timeout without stopping the mission clock."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    try:
        start = host.probe()["world_time"]
        host.wait(lambda: host.probe()["world_time"] >= start + 22, "keep the final attack engaged", 38)
        assert not host.probe("actors")["free"]
        print("All mission controllers still in use after 22 simulation seconds", flush=True)
    finally:
        assert host.call("enemy", action="freeze_all", enabled=False)["ok"]


def check_entrances(server, client, blocked, alternate):
    """Compare first live frames, including the untouched scripted attack."""
    for name, records in (("Host", server), ("Guest", client)):
        positions = {key: feet[:3] for key, feet in records["arrivals"]}
        entrants = [key for key, source in records["actors"] if source in blocked and key != source]
        assert len(entrants) == len(blocked), (name, entrants)
        for key in entrants:
            assert math.dist(positions[key], alternate) < .65, (name, hex(key), positions[key])
        for key, point in blocked.items():
            assert math.dist(positions[key], point) < .65, (name, hex(key), positions[key])
        print(f"{name} saw both extra soldiers at the cleared entrance and both originals at their own", flush=True)


def defend(host, guest):
    """Defend the Treneska position through native spawn, damage and death callbacks."""
    initial = guest.probe()["kills"]
    passes = int(host.probe("rules")["enemy_count"])
    assert host.probe("defence", start=True, interrupt=passes > 1)["watching"]
    assert guest.probe("defence", start=True)["watching"]
    for key in (0x72AE332601C7CBA8, 0x72AE332601C7D0A5, 0x72AE332601C7D0A6,
                0x72AE332601C7D196, 0x72AE332601C7D19C):
        visit(host, guest, key)
        time.sleep(1.3)  # Give each ambush time to begin before the next crossing.

    # These twenty placements feed the three waves' counters. Their pool
    # indices are reused, so choose targets from both live rosters by key.
    attackers = {0x72AE332601C70000 | index for index in (
        0xD149, 0xD14A, 0xD14B, 0xDDEF, 0xDE13,
        0xD172, 0xD171, 0xD170, 0xD16F, 0xD197, 0xD199,
        0xD1E3, 0xD1E4, 0xD1C4, 0xD1C3, 0xD1C2, 0xD1C1, 0xDDF4, 0xDDF2, 0xDDF1)}
    # The opening relay also sends three soldiers without a death counter.
    # Clear those with their wave, leaving the twenty mission checks intact.
    escorts = {0x72AE332601C70000 | index for index in (0xDDF3, 0xDDF0, 0xD6E9)}
    seat = guest.probe("lobby")["slot"]
    seen = {key: set() for key in attackers}
    attempts = {}
    held = False
    # Stand on one entrance in the second attack. Two delayed placements
    # are inside the clearance radius. Only the third entrance is free.
    blocked = {0x72AE332601C7D16F: [-827.138, -.738, 503.051],
               0x72AE332601C7D170: [-825.988, -1.289, 501.814]}
    entrance = blocked[0x72AE332601C7D170]
    alternate = [-825.669, -.72, 504.833]
    waiting = guest.probe()["position"][:3] if passes > 1 else None
    prior = None
    # A lossy link and rescues can take the chase beyond 90 seconds. Require
    # confirmed deaths for extra time and keep a hard limit on the whole fight.
    deadline = time.monotonic() + 90 * passes
    limit = deadline + 90 * passes
    casualties = 0
    while not host.probe("objectives")["counts"][0]:
        if time.monotonic() >= deadline:
            current = host.probe("defence")["total"]
            if current > casualties and time.monotonic() < limit:
                casualties = current
                deadline = min(limit, time.monotonic() + 30)
                print(f"Defence continuing after {current} confirmed deaths", flush=True)
                continue
            living = {hex(k): (a["health"], attempts.get(k, 0)) for k, a in enemies(host).items()
                      if a.get("source", k) in attackers}
            raise TimeoutError(f"Defence stalled after {guest.probe()['kills'] - initial} guest kills, HP and attempts {living}")
        roster = enemies(host)
        # The final nine placements compete for fewer free controllers. Keep
        # the front line alive long enough to exercise the waiting arrivals.
        if passes > 1 and not held and any(a.get("source") == 0x72AE332601C7D1C1 for a in roster.values()):
            if not host.probe("actors")["free"]:
                before = time.monotonic()
                hold_attack(host)
                duration = time.monotonic() - before
                deadline += duration
                limit += duration
                held = True
                continue
        if passes > 1 and prior is None and any(a.get("source") == 0x72AE332601C7D171 for a in roster.values()):
            prior = host.probe()["position"][:3]
            host.move(entrance)
        peers = enemies(guest)
        target = None
        for key, actor in roster.items():
            source = actor.get("source", key)
            if key not in peers or (source not in attackers and source not in escorts):
                continue
            assert peers[key].get("source", key) == source
            if source in attackers:
                seen[source].add(key)
            # Avoid pursuing one moving target while ignoring everyone else.
            if target is None or attempts.get(key, 0) < attempts.get(target, 0):
                target = key
        if prior and all(seen[source] for source in blocked):
            host.move(prior)
            prior = []
        if not target:
            # A melee kill can otherwise leave the guest occupying the last
            # free entrance while both players wait for the next arrival.
            if prior and math.dist(guest.probe()["position"][:3], entrance) < 7:
                try:
                    guest.move(waiting)
                except PlayerDown:
                    rescue_defender(host, guest)
            if all(len(ids) == passes for ids in seen.values()) and not any(
                    a.get("source", k) in attackers for k, a in roster.items()):
                # The final script runs several seconds after combat has ended.
                host.wait(lambda: host.probe("objectives")["counts"][0], "confirm the last defence wave", 12)
                break
            time.sleep(.4)
            continue
        x, y, z = roster[target]["position"][:3]
        # The patrol can run past the player or crouch behind cover.
        # Change approach after two swings from one side of the soldier.
        count = attempts.get(target, 0)
        attempts[target] = count + 1
        heading = (count // 2 % 4) * math.pi / 2
        try:
            guest.move([x - math.sin(heading) * .9, y, z - math.cos(heading) * .9], heading)
        except PlayerDown:
            rescue_defender(host, guest)
            continue
        time.sleep(.08 if count >= 2 else .18)
        opponent = enemies(guest).get(target)
        if opponent:
            if count >= 2:
                aim_at_torso(guest, opponent)
            if not guest.probe("swing")["swing"]:
                rescue_defender(host, guest)
                continue
            time.sleep(.24)
    # The server can hit a nearby patrolman during the same fight. Require
    # one credit per distinct victim instead of assuming a fixed kill count.
    log = host.probe("defence")
    peer = guest.probe("defence")
    count = log["total"]
    assert 0 < count <= len(log["deaths"]), (count, log)
    victims = [d["key"] for d in log["deaths"][-count:] if d["slot"] == seat]
    assert victims and len(victims) == len(set(victims)), list(map(hex, victims))
    kills = guest.probe()["kills"] - initial
    assert kills == len(victims), (kills, list(map(hex, victims)))
    if passes > 1:
        assert held, "the last wave did not fill the controller pool"
        check_entrances(log, peer, blocked, alternate)
        # A native soldier can kill a new arrival between two swings.
        # Require the same live identities on both copies, even for those
        # short-lived actors, without assuming simultaneous debugger polls.
        def deployed(data):
            return {(key, source) for key, source in data["actors"] if source in attackers}

        server, client = deployed(log), deployed(peer)
        assert server == client, (server - client, client - server)
        for source in attackers:
            group = {key for key, origin in server if origin == source}
            assert source in group and len(group) == passes, (hex(source), list(map(hex, group)))
        print(f"Both copies observed {len(server)} live attackers from {len(attackers)} placements", flush=True)
        assert log["interrupted"] and log["continued"], log
        print(f"Interrupted {log['interrupted']:x} during movement, reached completion checks, reacquired {log['reacquired']}", flush=True)
    print(f"Survived all three waves with {kills} guest kills", flush=True)


def foundry(clients, ready=None):
    """Share the demolition and optionally bring a late player in to open the exit."""
    host, guest, *others = clients
    operators = (clients[7], clients[3], host) if len(clients) == 8 else (guest, host, guest)
    targets = (0x90CD92F1B5B64C00, 0x90CD92F1B5B93A00, 0x90CD92F1B5BA3400)
    unit = LEVELS[3]
    for source, key in zip(operators, targets):
        destroy(source, guest if source is host else host, unit, key, 1)
    for client in clients:
        client.wait(lambda: client.probe("objectives")["counts"][1] == 1,
                    "credit the three destroyed targets", 12)
    leader = clients[6] if len(clients) == 8 else guest
    if ready:
        leader = host.party.add("Late")
        leader.join()
        ready(host, leader)
        others.append(leader)

        def parts(client, key):
            props = client.probe("props", unit=unit, target=key, part=256)["props"]
            return [(p["part"], p["state"]) for p in props]

        for key in targets:
            states = parts(host, key)
            assert states == [(255, -1)], states
            leader.wait(lambda: parts(leader, key) == states, f"restore destroyed target {key:x}", 8)
        leader.wait(lambda: leader.probe("objectives")["counts"] == host.probe("objectives")["counts"],
                    "receive the demolition objective", 8)
    visit(host, leader, 0x72AE3F11C3C8AC55)
    totals = final_counts(host, guest, 12)
    assert totals[1] == 2, totals
    for client in others:
        client.wait(lambda: client.probe("objectives").get("counts") == totals, "credit the exit", 4)
    finish(host, guest, totals, *others)
    print(f"Foundry saved with two objectives after {leader.name} entered the exit", flush=True)


def story(host, guest, level, late_join=None):
    """Lead with alternating players, including early objectives in adjoining units."""
    if level == 0:
        street(host, guest, False)
        return

    def approach(unit):
        if (level, unit) == (1, 3):
            visit(host, guest, 0x72AE3919FA7FD0CE)
        elif (level, unit) == (6, 4):
            visit(host, guest, 0x72AE4AFC91A3B255)
            time.sleep(3.5)  # The dockyard moves its primary onto a timer.
        elif (level, unit) == (8, 4):
            visit(host, guest, 0x72AE5CDF28C7B25B)

    travel(host, guest, level, approach)
    if level == 1:
        defend(host, guest)
    elif level == 3:
        foundry((host, guest), late_join)
        return
    elif level == 4:
        destroy(guest, host, LEVELS[level], 0x90CD98E9851DC700, 3)
        visit(host, guest, 0x72AE45098D0FD7B3)
    elif level == 5:
        visit(host, guest, 0x72AE391DCB0FEA4C)
        time.sleep(4)
        visit(host, guest, 0x72AE391DCB0FC4EF)
    elif level == 6:
        for key in (0x72AE4AFE79EBB1B9, 0x72AE4AFE79EBB1B5, 0x72AE4AFE79EBB1E0,
                    0x72AE4AFE79EBB190, 0x72AE4AFF6E0FB16B):
            visit(host, guest, key)
            time.sleep(.7)
    elif level == 7:
        visit(host, guest, 0x72AE50F17E7FD824)
        time.sleep(4)
        visit(host, guest, 0x72AE50F17E7FD828)
    elif level == 8:
        visit(host, guest, 0x72AE56EB300FB7FA)
    totals = final_counts(host, guest, 55 if level == 6 else 15)
    finish(host, guest, totals)
    print(f"Level {level} completed through mission scripts with matching totals {totals}", flush=True)
