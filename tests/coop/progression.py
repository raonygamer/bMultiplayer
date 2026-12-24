"""Exercise the native quit, failure, results, and profile save paths."""

import time

from lobby import press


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
    for _ in range(16):
        current = page(client)
        if current.lower().startswith("blacktitlemenu") or current == "MissionModeSelect" or client.call("mission").get("mission"):
            return
        if current.startswith(("Results", "Unlocks")):
            client.key("Return")
        time.sleep(.8)
    raise AssertionError(f"{client.name} did not finish saving on {page(client)}")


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
