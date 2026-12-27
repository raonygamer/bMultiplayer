"""Exercise a server without a local player, debug mission launch or menu input."""

import math
import time

from link import body
from progression import final_counts, save, skip_ending
from travel import activate, enter, settled, wait_at_door


def dedicated(party):
    """Start on the first guest, run one- and two-person replication and recover a wipe."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "level": 3, "difficulty": 1})
    server.logged("multiplayer: dedicated 127.")
    waiting = server.probe("lobby")
    assert waiting["slot"] == 15 and not waiting["members"] and not waiting["callsigns"], waiting
    assert not server.call("mission").get("mission")
    first = party.add("One")
    server.logged("multiplayer: dedicated mission 3 difficulty 1", 40)
    first.join()
    first.wait(lambda: first.probe().get("control"), "enter the unattended campaign", 30)
    server.wait(lambda: body(server, 1) == 1, "create the first remote on the server", 10)
    for client in (server, first):
        state = client.probe()
        assert state["dedicated"] and state["members"] == 2 and state["level"] == 3
        assert [peer["slot"] for peer in state["players"]] == [1], state
        assert client.call("mission")["difficulty"] == 1
        assert body(client, 0) == 0
    print("One human joined an unattended server with no player zero", flush=True)
    second = party.add("Two")
    second.join()
    second.wait(lambda: second.probe().get("control"), "join the active campaign", 30)
    for client, slots in ((server, (1, 2)), (first, (2,)), (second, (1,))):
        client.wait(lambda: client.probe()["members"] == 6 and
                    all(body(client, slot) == 1 for slot in slots), "replicate the two human players", 12)
        assert body(client, 0) == 0
        assert [p["slot"] for p in client.probe()["players"]] == [1, 2]
    time.sleep(2.2)
    before = second.probe("gunfire")
    magazine = first.probe()["rounds"]
    first.key("Mouse1", .48)
    shots = magazine - first.probe()["rounds"]
    assert shots > 0
    second.wait(lambda: second.probe("gunfire")["sounds"] == before["sounds"] + shots, "hear the first guest", 6)
    print(f"Server replicated two players and relayed {shots} accepted shots", flush=True)
    activate(second, first, 1)
    wait_at_door(second, first, 1)
    assert server.probe()["unit"] == 1
    enter(first, 2, 2)
    for client in (server, first, second):
        client.wait(lambda: settled(client, 2), "advance only when both humans reach the gate", 25)
        assert body(client, 0) == 0
    print("Dedicated campaign held the first guest and advanced both together to unit 2", flush=True)
    first.probe("down")
    time.sleep(.5)
    assert not server.probe().get("failed")
    second.probe("down")
    server.wait(lambda: server.lines().count("multiplayer: dedicated mission") == 2, "restart after a squad wipe", 15)
    for client in (first, second):
        client.wait(lambda: client.lines().count("multiplayer: restored ") == 2 and client.probe().get("control"),
                    "join the new load exactly once", 60)
    print("Both players followed one automatic squad retry", flush=True)


def rotation(party):
    """Finish a mission and save on the guest while the server has no human at the results screen."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "level": 0, "difficulty": 0})
    server.logged("multiplayer: dedicated 127.")
    guest = party.add("Human")
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "play the first mission", 35)
    server.wait(lambda: body(server, 1) == 1, "create the guest actor", 8)
    storage = guest.root / "storage"
    before = {p: p.stat().st_mtime_ns for p in storage.rglob("Profile")}
    server.probe("victory")
    totals = final_counts(server, guest, 6)
    skip_ending(guest)
    time.sleep(2)
    save(guest)
    server.wait(lambda: server.lines().count("multiplayer: dedicated mission") == 2,
                "restart from results without local input", 30)
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") == 2 and guest.probe().get("control"),
               "follow the next load after saving", 40)
    assert guest.probe()["level"] == 0 and not guest.probe("objectives")["counts"][0]
    assert server.probe()["members"] == guest.probe()["members"] == 2
    assert any(p.stat().st_size and p.stat().st_mtime_ns > before.get(p, 0) for p in storage.rglob("Profile"))
    print(f"Guest saved {totals} and rejoined the next attempt without server input", flush=True)


def patrol(party):
    """Start with blank server storage. Expose a guest and check the actual AI target identities."""
    profiles = party.profiles
    party.profiles = party.root / "unused-server-storage"
    party.profiles.mkdir()
    server = party.add("Server", host=True, rules={"role": "dedicated", "level": 0, "difficulty": 0})
    party.profiles = profiles
    server.logged("multiplayer: dedicated 127.")
    guest = party.add("Human")
    server.logged("multiplayer: dedicated mission 0 difficulty 0", 45)
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "receive the fresh campaign", 35)
    server.wait(lambda: body(server, 1) == 1, "create the guest actor", 8)
    assert server.call("enemy", action="ignore", enabled=False)["ok"]
    print("Blank server storage booted directly into Veblensk", flush=True)

    def candidates():
        roster = server.probe("actors", targets=True)
        anchor = roster["local_target"]
        human = next((actor["target_id"] for actor in roster["actors"] if actor["partner"] == 1), None)
        assert human is not None and human >= 0 and human != anchor
        for actor in roster["actors"]:
            index = actor["selected"]
            if actor["type"] < 36 or actor["state"] or actor["health"] <= 0 or index < 0:
                continue
            target, visible, _, distance = actor["targets"][index]
            if visible and target >= 0:
                assert target != anchor, (actor["key"], target, human, distance)
                yield actor, target, human, distance, roster

    def battle():
        for actor, target, human, distance, roster in candidates():
            if actor["fire"] and 3 < distance < 38:
                if target == human:
                    return actor, None
                for ally in roster["actors"]:
                    if ally["target_id"] == target and 29 <= ally["type"] <= 31:
                        return actor, ally["position"][:3]

    attacker, post = server.wait(battle, "observe the opening battle", 25)
    if post:
        guest.move(post)
    else:
        post = guest.probe()["position"][:3]
    time.sleep(.4)
    roster = server.probe("actors", targets=True)["actors"]
    remote = next(row for row in roster if row["partner"] == 1)
    soldier = attacker
    # Use the same native target routine with the anchor and the real guest.
    assert not server.call("enemy", action="target", slot=soldier["slot"], target=-2)["ok"]
    assert server.call("enemy", action="target", slot=soldier["slot"], target=remote["slot"])["ok"]
    first = time.monotonic()
    observed = set()
    while time.monotonic() - first < 8:
        for actor, target, human, distance, _ in candidates():
            if target == human and actor["fire"]:
                observed.add(actor["key"])
        time.sleep(.075)
    assert observed, ("no enemy fired at the guest", attacker["key"], post)
    assert server.call("enemy", action="target", slot=soldier["slot"], target=-1)["ok"]
    print(f"Enemy shooters targeting the guest {len(observed)}, targeting the server anchor 0", flush=True)


def correction(party):
    """A local jump onto an objective cannot teleport the server or award a pickup."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "level": 0, "difficulty": 0})
    server.logged("multiplayer: dedicated 127.")
    guest = party.add("Human")
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "take control", 35)
    server.wait(lambda: body(server, 1) == 1, "see the guest", 8)
    start = guest.probe()["position"][:3]
    intel = next(item for item in server.probe("objectives")["collectibles"] if item["key"] == 0x72AE2D2C5039ACEA)
    point = intel["position"][:3]
    assert math.dist(start, point) > 100
    assert not guest.probe("placement", slot=1, point=point)["ok"]
    assert guest.call("player", action="move", position=point, heading=0.)["ok"]
    guest.logged("multiplayer: position corrected", 5)
    guest.wait(lambda: math.dist(guest.probe()["position"][:3], start) < 1, "reconcile the local player", 4)
    time.sleep(.6)
    assert math.dist(server.probe()["position"][:3], start) < 1
    assert guest.lines().count("multiplayer: position corrected") == 1
    for client in (server, guest):
        current = client.probe("objectives")
        assert intel["key"] in current["items"] and current["counts"][4] == 0
    guest.move(point)
    guest.logged("shared action", 7)
    assert server.probe("objectives")["counts"][4] == guest.probe("objectives")["counts"][4] == 1
    print("Rejected an unauthorized jump onto intel, corrected once and accepted the server placement", flush=True)
