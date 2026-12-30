"""Check party membership, overlapping rescues and safe landings."""

import itertools
import math
import time
from concurrent.futures import ThreadPoolExecutor

from combat import enemies
from lobby import host_room, press
from progression import page
from story import foundry, launch_easy, select_mission
from travel import activate, enter, pose, scripts, settled, wait_at_door


def confirmed(client, members):
    state = client.probe()
    if state["members"] != sum(1 << slot for slot in members) or state["slot"] not in members:
        return False
    pool = client.probe("actors")
    actors = pool.get("actors", ())
    team = [a for a in actors if a["partner"] != 15]
    expected = members - {state["slot"]}
    if sorted(a["partner"] for a in team) != sorted(expected):
        return False
    count = 16 + len(expected)
    return (pool["count"] == count and pool["capacity"] == pool["behaviours"] == 24 and not pool["free"]
            and len({a["assembly"] for a in actors if "assembly" in a}) == count
            and len({a["slot"] for a in team if 16 <= a["slot"] < 24}) == len(expected)
            and pool["inline"] == 17 and pool["fixtures"] <= pool["limit"])


def formation(clients):
    for client in clients:
        client.wait(lambda: client.probe().get("control"), "take control")
        if client != clients[0]:
            client.logged("multiplayer: regrouped", 15)
    for client in clients:
        client.wait(lambda: confirmed(client, set(range(8))), "see seven partners and sixteen enemies with active physics", 12)
    keys = enemies(clients[0]).keys()
    assert len(keys) == 16
    for client in clients[1:]:
        client.wait(lambda: enemies(client).keys() == keys, "match sixteen mission enemies by script identity", 8)
    positions = [client.probe()["position"][:3] for client in clients]
    closest = min(math.dist(a, b) for a, b in itertools.combinations(positions, 2))
    assert closest >= .75, positions
    print(f"All eight copies agree on the squad, nearest pair {closest:.2f} m apart", flush=True)


def spectator(host, guest, ally):
    """Follow during full turns, swap shoulders and subjects, then lose and regain control."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    slot = ally.probe("lobby")["slot"]
    x, _, z = host.probe()["position"][:3]
    gx, _, gz = guest.probe()["position"][:3]
    heading = math.atan2(x - gx, z - gz)
    guest.look(heading, -.16)
    normal = guest.probe()["fov"]
    with guest.holding("Mouse3"):
        guest.wait(lambda: guest.probe()["zoom"] > 1.05, "aim before dying", 4)
        guest.probe("down")
        guest.wait(lambda: guest.probe()["spectating"] == 0, "follow the host while still holding aim", 10)
        time.sleep(.25)
        watched = guest.probe()
        assert watched["zoom"] == 1. and abs(watched["fov"] - normal) < .1, watched

    def following(subject, shoulder):
        state = guest.probe()
        return state["spectating"] == subject and state["shoulder"] == shoulder and not state["hud"] and not state["control"]

    guest.wait(lambda: following(0, 0), "watch from the right shoulder", 10)
    assert guest.probe()["can_switch"]
    visible = set()
    aimed = False
    for turn in range(8):
        host.look(math.remainder(heading + math.pi * .5 * turn, math.tau))
        time.sleep(.5)
        watched = guest.probe()
        # BLACK chooses detail and submits scenery from its own view before
        # RenderWare draws. A late frame-only override leaves both at the body.
        assert math.dist(watched["lod_eye"][:3], watched["eye"]) < .001, watched
        assert math.dist(watched["lod_gaze"], watched["gaze"]) < .00001, watched
        if not watched["body_visible"]:
            continue  # Camera obstruction can legitimately force eyes.
        actors = guest.probe("actors", joints=True)["actors"]
        subject = next(actor for actor in actors if actor["partner"] == 0)
        joints = subject["joints"]
        # A partial native pose copies the chest into the head and left arm
        # and collapses both legs onto the pelvis. Check the actual draw.
        lengths = [math.dist(joints[a][3][:3], joints[b][3][:3]) for a, b in
                   ((6, 16), (8, 9), (9, 10), (17, 18), (22, 23))]
        assert min(lengths) > .07 and subject["posed"], (turn, lengths, subject["posed"])
        visible.add(subject["draw"])
        if not aimed:
            with guest.holding("Mouse3"), host.holding("Mouse3"):
                host.wait(lambda: host.probe("weapon_pose")["aiming"], "raise watched sights", 4)
                time.sleep(.45)
                assert following(0, 0) and guest.probe()["body_visible"]
                assert abs(guest.probe()["fov"] - normal) < .1
                copy = next(a for a in guest.probe("actors")["actors"] if a["partner"] == 0)
                assert copy["draw"] != subject["draw"], "shoulder view lost the aimed actor"
                aimed = True
    assert aimed and len(visible) >= 3, visible

    with guest.holding("Mouse1"):
        time.sleep(.6)
        assert following(0, 1)
    for button, subject, shoulder in (("e", slot, 1), ("q", 0, 1), ("r", slot, 1),
                                      ("Mouse1", slot, 2), ("Mouse1", slot, 0)):
        guest.key(button)
        guest.wait(lambda: following(subject, shoulder), f"switch with {button}", 3)
        if shoulder == 2:
            assert not guest.probe()["body_visible"]

    host.key("Escape")
    host.wait(lambda: host.probe()["paused"], "pause the mission", 5)
    with guest.holding("r"):
        time.sleep(.4)
        host.key("Escape")
        host.wait(lambda: host.probe()["control"], "resume the mission", 5)
        time.sleep(.4)
        assert following(slot, 0)
    ally.close()
    guest.wait(lambda: following(0, 0) and not guest.probe()["can_switch"], "follow the remaining player", 18)
    host.key("f", 3.2)
    guest.wait(lambda: guest.probe()["control"] and guest.probe()["hud"], "restore input and HUD after revival", 7)
    assert abs(guest.probe()["fov"] - normal) < .1
    print(f"Checked {len(visible)} shoulder poses, 3 views, focus, pause, disconnect and revival.")


def team_rescue(host, guest, ally):
    """Compete for one rescue, then recover two players with the same Interact hold."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    clients = (host, guest, ally)

    def position(client):
        return client.probe()["position"][:3]

    def down(client):
        client.probe("down")
        client.wait(lambda: client.probe()["state"] in (2, 3), "fall", 4)

    centre, left, right = map(position, clients)
    maximum = host.probe()["health"]
    assert all(client.probe("rules")["respawn_health_percent"] == 35 for client in clients)
    assert all(client.probe()["health"] == maximum for client in clients)
    restored = maximum * .35

    def arrange():
        for client, feet in zip(clients, (left, right, centre)):
            client.move(feet)
        time.sleep(.6)
        for a, b in itertools.combinations(map(position, clients), 2):
            assert .75 < math.dist(a, b) < 2.4, (a, b)

    arrange()
    down(guest)
    with ThreadPoolExecutor(max_workers=1) as pool:
        first = pool.submit(ally.key, "f", 3.7)
        guest.wait(lambda: guest.probe()["rescue"] > .42, "start first rescue", 3)
        host.key("f", .52)
        during = guest.probe()
        assert during["rescue"] > .52 or during["control"], during
        first.result()
        guest.wait(lambda: guest.probe()["control"], "keep first helper's progress", 1)
        assert math.isclose(guest.probe()["health"], restored)

        arrange()
        down(host)
        down(guest)
        ally.wait(lambda: sum(p["down"] for p in ally.probe()["players"]) == 2, "see both casualties", 4)
        hold = pool.submit(ally.key, "f", 3.3)
        for client in (host, guest):
            client.wait(lambda: client.probe()["rescue"] > .35, "progress both holds", 2)
        for client in (host, guest):
            client.wait(lambda: client.probe()["control"], "recover both controllers", 3)

        # Put a lower seat on a newly revived player's spot as though
        # the other landing arrived a packet later.
        shared = position(guest)
        before = guest.lines().count("multiplayer: regrouped ")
        host.move(shared)
        guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") > before,
                   "yield the shared landing", 3)
        hold.result()
        assert math.dist(position(host), shared) < .25
        assert math.dist(position(guest), shared) > .75
    time.sleep(.8)
    positions = list(map(position, clients))
    assert all(math.isclose(client.probe()["health"], restored) for client in (host, guest))
    assert ally.probe()["health"] == maximum
    for a, b in itertools.combinations(positions, 2):
        assert math.dist(a, b) > .75, positions
    print("Helpers kept separate progress. Two teammates revived and separated on one hold.", flush=True)


def full_room(party, ready):
    """Launch from the host's room after all seven guests have selected a profile."""
    host = party.add("Host", host=True, lobby=True)
    host_room(host, party.port)
    players = [host]
    for slot in range(1, 8):
        guest = party.add(f"Guest{slot}")
        guest.boot()
        guest.wait(lambda: guest.probe()["slot"] == slot, "take a seat before mission select", 8)
        players.append(guest)
    for client in players:
        client.wait(lambda: client.probe()["members"] == 255, "fill the room", 6)
        assert page(client).lower().startswith("blacktitlemenu")
    press(host, "Return")
    select_mission(host, 3)
    launch_easy(host, 3)
    for guest in players[1:]:
        guest.join()
    ready(host, players[1])
    for client in players:
        client.wait(lambda: settled(client, 1), "finish the simultaneous load", 18)
        cast = client.probe("actors")["actors"]
        assert {a["partner"] for a in cast if a["partner"] != 15} == set(range(8)) - {client.probe()["slot"]}
    print("All eight started Foundry from the same room", flush=True)

    pair = players[:2]
    starts = [client.probe()["position"][:3] for client in pair]
    scripts(*pair)
    for client, start in zip(pair, starts):
        client.move(start)
    # The final wave can arrive well after the initial script. Check live
    # roster capacity separately from the deadline for loading partners.
    host.wait(lambda: host.probe("actors")["count"] == 23, "spawn the last wave", 110)
    formation(players)


def fill(party, host, ready):
    """Keep every native AI slot occupied while adding all seven guests."""
    host.enter(3)
    clients = [host]
    for slot in range(1, 8):
        guest = party.add(f"Guest{slot}")
        clients.append(guest)
        guest.join()
        assert guest.probe()["slot"] == slot
        if slot == 1:
            ready(host, guest)
            scripts(host, guest)
            # Stay near the launch point after both scripts have filled the mission roster.
            host.move([200.82, 18.75, -8.43])
            guest.move([201, 18.75, -7.2])
    formation(clients)
    return clients


def squad_story(party, host, ready):
    """Hold each Foundry door until the eighth player arrives, then finish and save."""
    clients = fill(party, host, ready)
    for unit in range(1, 5):
        leader, last = clients[8 - unit], clients[unit - 1]
        activate(leader, last, unit)
        for client in clients:
            client.wait(lambda: pose(client)["next"] and not client.probe()["transition"],
                        f"activate unit {unit + 1}", 16)
        if unit == 4:
            break  # The demolition area stays alongside unit four.
        wait_at_door(leader, last, unit)
        for client in clients:
            if client not in (leader, last):
                enter(client, 2, unit + 1)
        # Stacking the entrants at one narrow door deliberately makes the
        # server separate some bodies outside its trigger. Their own HUD and
        # all seven observers must still see the same seven arrivals.
        expected = {seat: 0 if client is last else unit + 1 for seat, client in enumerate(clients)}
        for client in clients:
            client.wait(lambda: {p["slot"]: p["waiting"] for p in client.probe()["players"]} == expected,
                        "agree on everyone waiting for the last teammate", 8)
        assert all(settled(client, unit) for client in clients)
        enter(last, 2, unit + 1)
        for client in clients:
            client.wait(lambda: settled(client, unit + 1), "switch the entire squad", 20)
            assert client.probe()["members"] == 255
            client.wait(lambda: all(not p["waiting"] for p in client.probe()["players"]),
                        "clear the previous door for the whole squad", 5)
        print(f"Eight players crossed into unit {unit + 1} after {last.name} arrived", flush=True)
    foundry(clients)


def squad(party, host, ready):
    """Release slot 3 in a full room and admit the next player."""
    clients = fill(party, host, ready)
    waiting = party.add("Reserve")
    waiting.boot()
    waiting.logged("members 0x00 admission SERVER FULL", 8)
    assert waiting.probe()["members"] == 0
    assert host.probe()["members"] == 255
    clients[3].close()
    waiting.join()
    assert waiting.probe()["slot"] == 3
    clients[3] = waiting
    formation(clients)
    waiting.close()
    for client in party.clients:
        client.wait(lambda: confirmed(client, set(range(8)) - {3}), "remove the departing player", 22)
    print("Waiting player reused slot 3 without displacing any other player", flush=True)
