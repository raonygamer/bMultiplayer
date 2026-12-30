"""Exercise the native quit, failure, results, and profile save paths."""

import math
import time

from lobby import pause_game, press
from scenery import mission_links
from travel import centre, triggers


def page(client):
    return client.call("pages").get("current", "")


def title(client):
    client.wait(lambda: page(client).lower().startswith("blacktitlemenu"), "return to the lobby")


def quit_mission(client, failed=False):
    if not failed:
        client.key("Escape")
        client.wait(lambda: page(client) == "PauseMenu", "open the pause menu")
    # MissionFailedScene holds the buttons for a 78-frame banner first.
    time.sleep(4.8 if failed else 1.9)
    press(client, "Up", "Return")
    client.wait(lambda: page(client) == "ConfirmWarning", "confirm quitting", 6)
    time.sleep(1.9)
    press(client, "Up", "Return")
    title(client)


def paused_join(party, host, guest):
    """A late join can leave from the native page without dismissing another guest's options."""
    pause_game(host)
    guest.wait(lambda: host.probe()["paused"] and guest.probe()["paused"], "suspend both copies", 8)
    frozen = [client.probe()["world_time"] for client in (host, guest)]
    time.sleep(.6)
    guest.key("Escape")
    guest.wait(lambda: page(guest) == "PauseMenu", "open a private page under host lock", 6)
    time.sleep(1.2)
    press(guest, "Up", "Up", "Up", "Return")
    guest.wait(lambda: page(guest) == "PauseMenuOptionXbox", "open options", 6)
    late = party.add("Late")
    late.join()
    late.wait(lambda: late.probe()["paused"], "inherit the pause after restoring the mission", 15)
    time.sleep(1.5)
    quit_mission(late)
    host.wait(lambda: host.probe()["members"] == 3, "remove the departing guest", 12)
    assert [client.probe()["world_time"] for client in (host, guest)] == frozen
    assert page(guest) == "PauseMenuOptionXbox"
    host.key("Escape")
    guest.wait(lambda: guest.probe()["world_time"] > frozen[1], "restart the clock behind options", 8)
    assert page(guest) == "PauseMenuOptionXbox"
    print("Late guest joined and quit under host lock without moving the world or closing options", flush=True)


def leave(host, guest, failed=False):
    """A host brings both copies back. A guest's quit only affects its own copy."""
    if failed:
        host.probe("fail")
        for client in (host, guest):
            client.wait(lambda: page(client) == "MissionFailed", "open Mission Failed")
    quit_mission(host, failed)
    title(guest)
    time.sleep(3.5)
    assert host.probe()["members"] == guest.probe()["members"] == 3
    press(host, "Return")
    host.wait(lambda: page(host) == "MissionModeSelect", "reopen the selector", 8)
    host.enter(0)
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") >= 2, "follow the next mission", 60)
    guest.wait(lambda: guest.probe().get("control"), "control the guest", 45)
    guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") >= 2, "regroup on the new mission", 25)
    assert guest.probe()["level"] == host.probe()["level"] == 0
    quit_mission(guest)
    host.wait(lambda: host.probe()["members"] == 1, "release the departing guest", 8)
    time.sleep(4)
    assert guest.probe()["members"] == 0 and page(guest).lower().startswith("blacktitlemenu")
    assert host.probe()["control"] and host.probe()["level"] == 0
    print("Returned to one room, launched another mission and left independently", flush=True)


def save(client):
    """Confirm results and leave the title's own save flow intact."""
    first = not any((client.root / "storage").rglob("Profile"))
    prompts = ("memcardmessage", "VirtualKeyboard", "memcardslots")
    for _ in range(28 if first else 16):
        current = page(client)
        if current.lower().startswith("blacktitlemenu") or current == "MissionModeSelect" or client.call("mission").get("mission"):
            return
        if first and current in prompts:
            # Take the default callsign and the first empty slot. Do not
            # confirm memory card prompts on an existing profile.
            time.sleep(1.7)
            if page(client) == current:
                press(client, "Return")
        elif current.startswith(("Results", "Unlocks")):
            client.key("Return")
        time.sleep(.8)
    raise AssertionError(f"{client.name} did not finish saving on {page(client)}")


def street(host, guest, host_leads, link=None):
    """Have one player finish Veblensk through retail area scripts while the other stays at spawn."""
    leader, observer = (host, guest) if host_leads else (guest, host)
    first = len(mission_links(host))
    start = observer.probe()["position"][:3]
    areas = triggers(leader, True)
    # Street, rendezvous, upstairs, second street and the final approach.
    route = (0x72AE2D2C5038CB6E, 0x72AE2D2C5038D0C1, 0x72AE2D2C5039B20D,
             0x72AE2D2C5038DE08, 0x72AE2D2C5038D86A, 0x72AE2D2C5039B284,
             0x72AE2D2C5039CBDA, 0x72AE2D2C5039B87A, 0x72AE2D2C5038DE03)
    assert all(areas[key]["armed"] for key in route)
    for key in route:
        crossing = link and key == route[-1]
        if crossing:
            link.block = "both"
            time.sleep(3)  # Expire the last pose without expiring the room.
            # Exercise client prediction alone. A placement on the server
            # would legitimately complete the objective during the outage.
            for step in (key, route[-2]):
                point = centre(areas[step])
                assert guest.call("player", action="move", position=point, heading=0.0)["ok"]
                guest.wait(lambda: math.dist(guest.probe()["position"][:3], point) < 1,
                           "move the guest during the interruption", 3)
            time.sleep(.7)
            assert link.filtered and triggers(host, True)[key]["armed"]
            for client in (host, guest):
                assert not client.probe()["ending"] and not client.probe("objectives")["counts"][0]
            link.block = None
            host.wait(lambda: len(host.probe()["players"]) == 2, "restore the guest position", 6)
            time.sleep(.65)
            assert triggers(host, True)[key]["armed"], "unobserved area advanced the host"
            assert not host.probe("objectives")["counts"][0]
        leader.move(centre(areas[key]), script=key if key == route[-1] else None)
        for client in (host, guest):
            client.wait(lambda: not triggers(client, True)[key]["armed"], f"share script {key:x}", 5)

    totals = final_counts(host, guest, 6)
    assert totals[1] == 2, totals
    assert math.dist(start, observer.probe()["position"][:3]) < 1
    position = leader.probe()["position"][:3]
    assert math.dist(start, position) > 140
    if link:
        print(f"Host required a new observed crossing after losing {link.filtered} packets", flush=True)
    finish(host, guest, totals)
    # BLACK still triggers links after requesting mission completion. A
    # matching results screen alone did not catch missing shots in the fade.
    expected = mission_links(host)[first:]
    actual = mission_links(guest)
    assert expected and actual[-len(expected):] == expected, (len(actual), len(expected), actual[-10:], expected[-10:])
    print(f"Matched the last {len(expected)} mission links through the fade", flush=True)
    print(f"{leader.name} finished Veblensk from the street scripts and both profiles saved", flush=True)


def final_counts(host, guest, limit):
    """Read the host's native primary completion and compare the guest's live counters."""
    def complete():
        counts = host.probe("objectives").get("counts")
        return counts if counts and counts[0] == 1 else None

    totals = host.wait(complete, "finish the last primary through BLACK's script", limit)
    guest.wait(lambda: guest.probe("objectives").get("counts") == totals, "share the final totals", 4)
    return totals


def skip_ending(client):
    """Confirm the ending and credits independently on each peer."""
    def results_visible():
        current = page(client)
        if current == "FMVPlayer":
            press(client, "Return")
            time.sleep(.5)
        return current.startswith("Results")

    client.wait(results_visible, "show the results")


def finish(host, guest, totals, *others):
    """Require one shared result and a successful save on each copy."""
    # Replaying the host's last area after the result used to credit it twice.
    time.sleep(.5)
    for client in (host, guest, *others):
        assert client.probe("objectives")["counts"] == totals
    for client in (host, guest, *others):
        skip_ending(client)
    time.sleep(2)
    for client in (guest, *others):
        save(client)
        title(client)
    save(host)
    host.wait(lambda: page(host) == "MissionModeSelect", "return to the mission list")


def results(host, guest, host_first):
    """Run both save orders, including an active next mission behind the guest's results."""
    host.probe("victory")
    totals = host.probe("objectives")["counts"]
    assert totals[0] == 1
    guest.wait(lambda: guest.probe("objectives").get("counts") == totals, "receive the host's final primary", 4)
    for client in (host, guest):
        client.wait(lambda: page(client).startswith("Results"), "show the results")
    time.sleep(2)
    if not host_first:
        save(guest)
        title(guest)
        assert guest.probe()["members"] == 3 and page(host).startswith("Results")
    save(host)
    host.wait(lambda: page(host) == "MissionModeSelect", "let the host select another mission")
    host.enter(0)
    if host_first:
        time.sleep(2)
        assert page(guest).startswith("Results")
        save(guest)
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") >= 2, "join after saving", 45)
    guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") >= 2, "regroup after saving", 32)
    assert guest.probe()["level"] == 0 and guest.probe()["members"] == host.probe()["members"] == 3
    print("Results, profile saves and the next mission passed", flush=True)
