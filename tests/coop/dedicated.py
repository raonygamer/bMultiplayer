"""Exercise a server without a local player, debug mission launch or menu input."""

import math
import re
import time

from combat import isolate_shooter
from link import Link, body
from lobby import press
from progression import final_counts, save, skip_ending
from travel import activate, enter, partner_crossings, settled, wait_at_door


def moderation(party):
    """Admit a private guest and revoke an active operator without leaving a stranded mission."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "access": "invite", "level": 3})
    server.logged("multiplayer: dedicated 127.")
    invite = server.invitation()
    guest = party.add("Human", rules={"invite": invite})
    guest.boot()
    server.wait(lambda: server.probe("lobby")["members"] == 2, "admit the invited guest", 12)
    assert not server.call("mission")["mission"]
    server.command("op 1")
    guest.wait(lambda: guest.probe("lobby")["operator"], "grant operator")
    server.command("start 3 1")
    server.logged("multiplayer: dedicated mission 3 difficulty 1")
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "enter the protected mission")
    print("An invited operator entered the campaign", flush=True)
    server.command("ban 1")
    server.logged("banned seat 1", 6)
    guest.logged("BANNED BY HOST", 8)
    server.wait(lambda: server.probe()["members"] == 0, "remove the banned guest")
    guest.wait(lambda: not guest.call("mission").get("mission"), "leave the mission after a ban", 20)
    guest.wait(lambda: guest.call("pages").get("current", "").lower().startswith("blacktitlemenu"),
               "return to the title menu", 20)
    guest.wait(lambda: guest.probe("lobby").get("attract") is False, "open the room with idle playback disabled")
    denied = guest.probe("lobby")
    assert denied["admission"] == "BANNED BY HOST" and not denied["members"] and not denied["operator"], denied
    server.command("bans")
    server.logged("multiplayer: banned key ", 6)
    key = re.search(r"banned key ([0-9a-f]{64})", server.lines()).group(1)
    server.command("unban " + key)
    server.logged("ban removed", 6)
    assert invite not in guest.lines() and invite.split("#")[1] not in guest.lines()
    print("Banned operator returned to the lobby, no secret in guest logs, ban lifted", flush=True)


def capacity(party, public=False):
    """Reserve the simulation route, admit eight humans and recycle route eight."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "level": 3, "access": "public" if public else "lan"})
    server.logged("multiplayer: dedicated 127.")
    rules = {"invite": server.invitation(private=False)} if public else {}
    humans = []
    for slot in range(1, 9):
        client = party.add(f"Human{slot}", rules=rules)
        client.boot()
        client.wait(lambda: client.probe("lobby")["slot"] == slot, f"admit seat {slot}")
        humans.append(client)
    for client in [server, *humans]:
        client.wait(lambda: client.probe()["members"] == 510, "receive all eight human seats")
    server.command("op 8")
    humans[-1].wait(lambda: humans[-1].probe("lobby")["operator"], "grant the last player access")
    server.command("start")
    server.logged("dedicated mission 3")
    for client in humans:
        client.join()
        client.wait(lambda: client.probe().get("control"), "start playing")

    def present(client):
        state = client.probe()
        pool = client.probe("actors")
        expected = set(range(1, 9)) - {state["slot"]}
        partners = [a for a in pool.get("actors", []) if a["partner"] != 15]
        return (state["members"] == 510 and pool["capacity"] == pool["behaviours"] == 24 and
                sorted(a["partner"] for a in partners) == sorted(expected) and
                len({a["assembly"] for a in partners if "assembly" in a}) == len(expected) and
                all(16 <= a["slot"] < 24 for a in partners))

    for client in [server, *humans]:
        client.wait(lambda: present(client), "give each human a body and independent collider", 25)
    print("Eight guests and eight server-side colliders, simulation excluded", flush=True)
    humans.pop().close()
    for client in [server, *humans]:
        client.wait(lambda: client.probe()["members"] == 254 and body(client, 8) == 0, "clear route eight")
    last = party.add("Replacement", rules=rules)
    last.join()
    assert last.probe()["slot"] == 8 and not last.probe("lobby")["operator"]
    for client in [server, *humans, last]:
        client.wait(lambda: present(client), "recreate the final actor with a new owner", 20)
    print("The replacement in seat eight has a new body and no operator rights", flush=True)


def dedicated_crossings(party, count):
    """Let a lower seat arrive on top of a waiting higher seat in Naszran Town."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "level": 5, "access": "public"})
    server.logged("multiplayer: dedicated 127.")
    rules = {"invite": server.invitation(private=False)}
    humans = []
    for slot in range(1, count + 1):
        player = party.add(f"Player{slot}", rules=rules)
        player.boot()
        player.wait(lambda: player.probe("lobby")["slot"] == slot, f"admit seat {slot}")
        humans.append(player)
    server.command("start")
    server.logged("dedicated mission 5")
    for player in humans:
        player.join()
        player.wait(lambda: player.probe().get("control"), "take control")
    assert server.call("enemy", action="freeze_all", enabled=True)["ok"]
    for player in humans:
        player.wait(lambda: settled(player, 1), f"all {count} players ready in the first unit")
    partner_crossings(humans[0], humans[-1], server=server, others=tuple(reversed(humans[1:-1])))


def dedicated(party):
    """Start on the first guest, run one- and two-person replication and recover a wipe."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic", "level": 3, "difficulty": 1})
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
    one = server.probe("balance", slot=1)
    two = server.probe("balance", slot=2)
    assert one["slots"] != two["slots"], (one, two)
    print("Dedicated campaign held the first guest and advanced both together to unit 2", flush=True)
    activate(first, second, 2)
    wait_at_door(first, second, 2)
    enter(second, 2, 3)
    for client in (server, first, second):
        client.wait(lambda: settled(client, 3), "move beyond the checkpoint", 25)
    late = party.add("Late")
    late.join()
    late.wait(lambda: late.probe().get("control") and late.probe()["unit"] == 3, "join beyond the checkpoint", 25)
    late.probe("down")
    first.probe("down")
    time.sleep(.5)
    assert not server.probe().get("failed")
    second.probe("down")
    server.wait(lambda: server.lines().count("multiplayer: dedicated mission") == 2, "restart after a squad wipe", 15)
    for client in (first, second, late):
        client.wait(lambda: client.lines().count("multiplayer: restored ") == 2 and client.probe().get("control"),
                    "join the new load exactly once", 60)
    for client in (server, first, second, late):
        assert client.probe()["unit"] == 2, (client.name, client.probe()["unit"])
    for client, slot, issue in ((first, 1, one), (second, 2, two), (late, 3, two)):
        expected = sorted(gun[:2] for gun in issue["slots"])
        def restored():
            inventory = client.probe("inventory")
            return sorted(inventory["slots"]) == expected and inventory["ammo"] == issue["ammo"]
        client.wait(restored, "receive personal checkpoint ammo and magazines", 6)
        actual = server.probe("balance", slot=slot)
        assert actual["slots"] == issue["slots"], (slot, actual, issue)
        assert actual["ammo"] == issue["ammo"], (slot, actual, issue)
    print("Three guests including a late joiner returned from unit 3 to checkpoint 2", flush=True)


def operator(party):
    """Select and start a dedicated mission with the actual operator page."""
    server = party.add("Server", host=True, rules={"role": "dedicated"})
    server.logged("multiplayer: dedicated 127.")
    guest = party.add("Human")
    guest.boot()
    guest.wait(lambda: guest.probe("lobby")["slot"] == 1, "admit without a grant")
    assert not guest.probe("lobby")["operator"]
    server.command("op 1")
    guest.wait(lambda: guest.probe("lobby")["operator"], "receive private control status")
    time.sleep(2)
    press(guest, "Return")
    time.sleep(1.4)
    press(guest, "Right", "Down", "Right", "Down", "Return")
    server.logged("operator mission action 1", 10)
    server.logged("dedicated mission 1 difficulty 1", 30)
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "play the operator's selection")
    assert guest.probe()["level"] == 1 and guest.call("mission")["difficulty"] == 1
    server.command("deop 1")
    guest.wait(lambda: not guest.probe("lobby")["operator"], "withdraw the grant")
    print("Console delegated a mission selection to the native guest menu, then revoked it", flush=True)


def console(party):
    """Check manual launch, pause ownership and a replacement connecting to the same world."""
    server = party.add("Server", host=True, rules={"role": "dedicated"})
    server.logged("multiplayer: dedicated 127.")
    guest = party.add("Human")
    guest.boot()
    server.wait(lambda: server.probe("lobby")["members"] == 2, "admit without auto-start")
    server.command("start 2")
    server.logged("invalid server command")
    assert not server.call("mission")["mission"]
    server.command("op 1")
    server.logged("operator granted seat 1")
    server.command("players")
    server.logged("player 1 Human OP")
    server.command("start 3 1")
    server.logged("multiplayer: dedicated mission 3 difficulty 1")
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "start manually")
    guest.close()
    server.logged("multiplayer: dedicated suspended")
    server.wait(lambda: server.probe()["paused"], "freeze the empty mission", 5)
    clock = server.probe()["world_time"]
    time.sleep(.8)
    assert server.probe()["world_time"] == clock
    other = party.add("Other")
    other.join()
    server.logged("multiplayer: dedicated resumed")
    other.wait(lambda: other.probe().get("control"), "resume the original mission")
    assert server.probe()["world_time"] > clock
    assert server.lines().count("multiplayer: dedicated mission") == 1
    server.command("players")
    server.logged("player 1 Other")
    assert "player 1 Other OP" not in server.lines()
    server.command("lobby")
    server.logged("multiplayer: dedicated lobby")
    other.wait(lambda: not other.call("mission").get("mission"), "return the squad to the lobby")
    assert server.lines().count("multiplayer: dedicated mission") == 1
    print("Manual launch, empty-world clock freeze, reconnect and operator revocation passed", flush=True)


def rotation(party, finale=False):
    """Finish a mission and save on the guest while the server has no human at the results screen."""
    settings = {"role": "dedicated", "start_mode": "automatic", "level": 8 if finale else 0, "difficulty": 0}
    if finale:
        settings["access"] = "invite"
    server = party.add("Server", host=True, rules=settings)
    server.logged("multiplayer: dedicated 127.")
    guest = party.add("Human", rules={"invite": server.invitation()} if finale else None)
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "play the scheduled mission", 35)
    server.wait(lambda: body(server, 1) == 1, "create the guest actor", 8)
    assert guest.probe()["level"] == settings["level"]
    if finale:
        server.command("op 1")
        guest.wait(lambda: guest.probe("lobby")["operator"], "grant operator")
    storage = guest.root / "storage"
    before = {p: p.stat().st_mtime_ns for p in storage.rglob("Profile")}
    server.probe("victory")
    totals = final_counts(server, guest, 6)
    skip_ending(guest)
    time.sleep(2)
    save(guest)
    if finale:
        server.wait(lambda: not server.call("mission").get("mission"), "return to the dedicated lobby", 30)
        guest.wait(lambda: guest.call("pages").get("current", "").lower().startswith("blacktitlemenu"),
                   "reopen the room after the credits", 40)
        time.sleep(4)
        assert server.lines().count("multiplayer: dedicated mission ") == 1
        assert not server.call("mission").get("mission")
        lobby = guest.probe("lobby")
        assert lobby["operator"] and lobby["members"] == 2
        server.command("start 0 0")
    server.wait(lambda: server.lines().count("multiplayer: dedicated mission") == 2,
                "start the next scheduled mission", 30)
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") == 2 and guest.probe().get("control"),
               "follow the next load after saving", 40)
    assert guest.probe()["level"] == (0 if finale else 1) and not guest.probe("objectives")["counts"][0]
    assert server.probe()["members"] == guest.probe()["members"] == 2
    assert any(p.stat().st_size and p.stat().st_mtime_ns > before.get(p, 0) for p in storage.rglob("Profile"))
    destination = "an explicit restart after the finale" if finale else "automatic rotation"
    print(f"Guest saved {totals} and followed {destination}", flush=True)


def patrol(party):
    """Start with blank server storage. Expose a guest and check the actual AI target identities."""
    profiles = party.profiles
    party.profiles = party.root / "unused-server-storage"
    party.profiles.mkdir()
    server = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic", "level": 0, "difficulty": 0})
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
                    return actor, None, roster
                for ally in roster["actors"]:
                    if ally["target_id"] == target and 29 <= ally["type"] <= 31:
                        return actor, ally["position"][:3], roster

    attacker, post, roster = server.wait(battle, "observe the opening battle", 25)
    assert server.call("enemy", action="freeze_all", enabled=True)["ok"]
    isolate_shooter(server, roster, attacker["key"], guest.probe()["position"][:3])
    if post:
        guest.move(post)
    else:
        post = guest.probe()["position"][:3]
    time.sleep(.4)
    roster = server.probe("actors", targets=True)["actors"]
    remote = next(row for row in roster if row["partner"] == 1)
    # Check both identities while the brain is live. Clear the override so
    # the soldier has to select and fire at the guest on its own.
    assert not server.call("enemy", action="target", slot=attacker["slot"], target=-2)["ok"]
    assert server.call("enemy", action="target", slot=attacker["slot"], target=remote["slot"])["ok"]
    assert server.call("enemy", action="target", slot=attacker["slot"], target=-1)["ok"]
    assert server.call("enemy", action="freeze_all", enabled=False)["ok"]
    first = time.monotonic()
    fired = False
    previous = None
    while time.monotonic() - first < 8:
        for actor, target, human, distance, _ in candidates():
            if actor["key"] != attacker["key"]:
                continue
            if target == human and previous is not None and actor["rounds"] < previous:
                fired = True
            previous = actor["rounds"] if target == human else None
        time.sleep(.075)
    assert fired, ("soldier never fired at the guest", attacker["key"], post)
    print(f"Soldier {attacker['key']:x} fired at the guest with automatic targeting and ignored the server anchor", flush=True)


def correction(party):
    """A local jump onto an objective cannot teleport the server or award a pickup."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic", "level": 0, "difficulty": 0})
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
    server.wait(lambda: server.probe("locomotion", slot=1)["placement"] == 1, "retain server placement")
    guest.wait(lambda: math.dist(guest.probe()["position"][:3], start) < 1, "reconcile the local player", 4)
    time.sleep(.6)
    assert math.dist(server.probe("locomotion", slot=1)["position"], start) < .1
    assert guest.lines().count("multiplayer: regrouped by server placement") == 1
    for client in (server, guest):
        current = client.probe("objectives")
        assert intel["key"] in current["items"] and current["counts"][4] == 0
    guest.move(point)
    guest.logged("shared action", 7)
    assert server.probe("objectives")["counts"][4] == guest.probe("objectives")["counts"][4] == 1
    print("Rejected an unauthorized jump onto intel, reconciled the prediction and accepted the server placement", flush=True)


def locomotion(party, access="lan"):
    """Exercise native character physics with loss and silence on a guest's input stream."""
    with Link(party.port, protected=access != "lan") as link:
        options = {"role": "dedicated", "start_mode": "automatic", "level": 3}
        if link.protected:
            options.update(access=access, advertise="127.0.0.1", advertise_port=link.port)
        server = party.add("Server", host=True, rules=options)
        server.logged("multiplayer: dedicated 127.")
        if link.protected:
            invitation = server.invitation(private=access == "invite")
            assert f"/127.0.0.1:{link.port}/" in invitation
            guest = party.add("Walker", rules={"invite": invitation})
        else:
            guest = party.add("Walker", port=link.port)
        guest.join()
        guest.logged("multiplayer: regrouped by server placement", 25)

        def observed():
            return server.probe("locomotion", slot=1)

        def gap():
            return math.dist(observed()["position"], guest.probe()["position"][:3])

        guest.wait(lambda: guest.probe().get("control") and observed().get("playing"), "enter the simulation")
        initial = observed()
        assert initial["collider"] and not initial["kinematic"] and initial["diameter"] == 1
        assert abs(initial["view"][3][1] - initial["position"][1] - 1.45) < .01
        with guest.holding("w"):
            guest.wait(lambda: observed().get("speed", 0) > 4, "apply forward input")
            guest.wait(lambda: math.dist(initial["position"], observed()["position"]) > .6, "walk forward")
            link.block = "up"
            server.wait(lambda: observed().get("age", 0) > 300 and observed().get("speed") == 0,
                        "brake on silence", 4)
            stopped = observed()
            time.sleep(.45)
            assert math.dist(stopped["position"], observed()["position"]) < .08, observed()
            assert observed()["collider"] == initial["collider"]
        link.block = None
        guest.wait(lambda: observed().get("playing") and gap() < .12, "reconcile after input resumes", 6)
        guest.move(initial["position"], math.radians(initial["yaw"]))
        with guest.holding("s"):
            server.wait(lambda: observed().get("speed", 0) > 4, "walk backwards")
            time.sleep(3.7)
            wall = observed()
            time.sleep(.55)
            end = observed()
            assert end["speed"] > 4 and not end["kinematic"]
            # Foundry spawn meets the corner behind the player after several metres.
            assert 1 < math.dist(initial["position"], end["position"]) < 6, end
            assert math.dist(wall["position"], end["position"]) < .3, (wall, end)
        guest.wait(lambda: gap() < .07, "settle at the same wall on both machines", 5)
        # A soldier's crouch clip used to pin the collider for most of a second
        # even when its brain reported full walking speed. Use a clear lane.
        guest.move(initial["position"], math.radians(initial["yaw"]))
        guest.key("c")
        server.wait(lambda: observed().get("crouched"), "accept the crouch command", 4)
        start = observed()
        server.wait(lambda: observed().get("height", 2) < 1.25, "crouch the independent body", 4)
        lowered = observed()
        assert lowered["time"] - start["time"] < .3, (start, lowered)
        assert abs(lowered["view"][3][1] - lowered["position"][1] - 1.) < .02
        with guest.holding("w"):
            server.wait(lambda: observed().get("speed") == 2., "reach crouched walking speed", 4)
            walking = observed()
            server.wait(lambda: observed()["time"] - walking["time"] >= .28, "advance the solver", 2)
            moved = observed()
            assert math.dist(moved["body"], walking["body"]) > .42, (walking, moved)
            assert gap() < .45, (moved, guest.probe()["position"])
        server.wait(lambda: observed()["speed"] == 0, "stop crouch walking", 4)
        with guest.holding(("w", "a")):
            server.wait(lambda: observed().get("speed") == 2., "cap a diagonal at the crouched pace", 4)
            diagonal = observed()
            assert abs(math.hypot(*diagonal["move"][:3]) - 1) < .001
            yaw = math.radians(diagonal["yaw"])
            x, _, z = diagonal["move"][:3]
            forward = x * math.sin(yaw) + z * math.cos(yaw)
            side = z * math.sin(yaw) - x * math.cos(yaw)
            assert abs(forward - 3 * abs(side)) < .01, diagonal
        with guest.holding(("a", "Mouse3")):
            server.wait(lambda: abs(observed()["speed"] - 1.) < .01, "strafe while aiming and crouched", 4)
            local = guest.probe("locomotion", slot=1)
            assert abs(local["brainSpeed"] - 1.) < .01 and abs(local["height"] - 1.2) < .01, local
        assert link.filtered and link.dropped and link.duplicates
        if link.protected:
            assert invitation not in guest.lines()
            if access == "invite":
                assert invitation.split("#")[1] not in guest.lines()
            server.command("op 1")
            guest.wait(lambda: guest.probe("lobby")["operator"], "grant operator after the outage", 6)
            server.command("deop 1")
            guest.wait(lambda: not guest.probe("lobby")["operator"], "revoke operator after the outage", 6)
            assert guest.lines().count("multiplayer: restored ") == 1
            print(f"{access} room retained the original mission and delivered both operator changes", flush=True)
        print(f"Native wall, crouch, diagonal and stale-input brake passed. "
              f"{link.filtered} filtered, {link.dropped} dropped and {link.duplicates} duplicate packets.", flush=True)


def regroup_policy(party, enabled):
    """Verify menu and keyboard requests against server placement IDs."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "start_mode": "automatic",
                                                  "level": 3, "regroup": enabled, "regroup_delay_ms": 1750})
    server.logged("multiplayer: dedicated 127.")
    first = party.add("One")
    first.join()
    second = party.add("Two")
    second.join()
    server.wait(lambda: body(server, 1) == 1 and body(server, 2) == 1, "create both bodies", 10)
    first.wait(lambda: first.probe().get("control"), "receive control")
    time.sleep(1)

    def placement():
        return server.probe("locomotion", slot=1)["placement"]

    initial = placement()
    with first.holding("j"):
        time.sleep(1.4)
        assert placement() == initial
        time.sleep(1.1)
        assert placement() == initial + int(enabled)
    if enabled:
        press(first, "Escape")
        first.wait(lambda: first.call("pages")["current"] == "PauseMenu", "open pause")
        time.sleep(.9)
        press(first, "Down", "Down", "Return")
        time.sleep(1.1)
        assert placement() == initial + 1
        server.wait(lambda: placement() == initial + 2, "wait for server-timed menu regroup", 4)
    print(f"Server accepted {placement() - initial} manual regroups with enabled={enabled}", flush=True)
