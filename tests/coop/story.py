"""Run the campaign's actual primary objectives without forcing victory."""

import time

from combat import enemies
from progression import final_counts, finish, street
from travel import LEVELS, centre, travel, triggers


def visit(host, guest, key):
    """Enter from the guest and require the host to execute the same one-shot."""
    for client in (host, guest):
        client.wait(lambda: triggers(client, True).get(key, {}).get("armed"),
                    f"enable the mission trigger {key:x}", 12)
    guest.move(centre(triggers(guest, True)[key]))
    for client in (host, guest):
        client.wait(lambda: not triggers(client, True)[key]["armed"], f"execute the trigger {key:x}", 6)


def destroy(source, observer, unit, key, hits):
    """Break one piece at a time in the final resident unit and compare each state."""
    def pieces(client):
        props = client.probe("props", unit=unit, target=key, part=256)["props"]
        return [(p["part"], p["state"]) for p in props if p["damageable"]]

    current = pieces(source)
    assert current and current == pieces(observer), (key, current, pieces(observer))
    for _ in range(hits):
        result = source.probe("break", unit=unit, target=key, part=current[0][0])
        assert result.get("broken") == key, result
        source.wait(lambda: pieces(source) != current, f"damage {key:x}", 4)
        current = pieces(source)
        observer.wait(lambda: pieces(observer) == current, f"share {key:x} state {current}", 4)
    assert not current, (key, current)


def defend(host, guest):
    """Defend the Treneska position through native spawn, damage and death callbacks."""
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
    initial = guest.probe()["kills"]
    deadline = time.monotonic() + 90
    while not host.probe("objectives")["counts"][0]:
        if time.monotonic() >= deadline:
            raise TimeoutError(f"Defence stalled after {guest.probe()['kills'] - initial} guest kills")
        roster = enemies(host)
        peers = enemies(guest)
        target = next((key for key in roster if key in attackers and key in peers), None)
        if not target:
            time.sleep(.4)
            continue
        x, y, z = roster[target]["position"][:3]
        guest.move([x, y, z - .9])
        time.sleep(.18)
        if target in enemies(guest):
            guest.probe("strike", target=target)
            time.sleep(.24)
    kills = guest.probe()["kills"] - initial
    assert 0 < kills <= len(attackers), kills
    print(f"Survived all three waves with {kills} guest kills", flush=True)


def foundry(host, guest, ready):
    """Share the demolition and optionally bring a third player in to open the exit."""
    targets = (0x90CD92F1B5B64C00, 0x90CD92F1B5B93A00, 0x90CD92F1B5BA3400)
    unit = LEVELS[3]
    for index, key in enumerate(targets):
        source, observer = (host, guest) if index == 1 else (guest, host)
        destroy(source, observer, unit, key, 1)
    for client in (host, guest):
        client.wait(lambda: client.probe("objectives")["counts"][1] == 1,
                    "credit the three destroyed targets", 12)
    leader = guest
    if ready:
        leader = host.party.add("Late")
        leader.join()
        ready(host, leader)
        for key in targets:
            def parts(client):
                return [(p["part"], p["state"]) for p in client.probe("props", unit=unit, target=key, part=256)["props"]]

            states = parts(host)
            assert states == [(255, -1)], states
            leader.wait(lambda: parts(leader) == states, f"restore destroyed target {key:x}", 8)
        leader.wait(lambda: leader.probe("objectives")["counts"] == host.probe("objectives")["counts"],
                    "receive the demolition objective", 8)
    visit(host, leader, 0x72AE3F11C3C8AC55)
    totals = final_counts(host, guest, 12)
    assert totals[1] == 2, totals
    if ready:
        leader.wait(lambda: leader.probe("objectives")["counts"] == totals, "credit the exit", 4)
        finish(host, guest, totals, leader)
    else:
        finish(host, guest, totals)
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
        foundry(host, guest, late_join)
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
