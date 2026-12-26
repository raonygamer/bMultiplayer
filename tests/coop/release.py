"""Exercise deployed mods using menu input and read-only observations."""

import math
import time

from lobby import direct, press
from progression import page, quit_mission, title
from story import select_mission


def membership(client):
    """Read the last slot report, including transitions back to offline."""
    lines = (s for s in reversed(client.lines().splitlines()) if "multiplayer: slot " in s)
    return next(lines, "")


def multiplayer(client):
    title(client)
    time.sleep(2.6)
    press(client, "Down", "Return")
    time.sleep(2.6)


def connect(host, guest, by_address=False):
    multiplayer(guest)
    if by_address:
        press(guest, "Down", "Down", "Return")
        direct(guest, guest.party.port)
    else:
        # Set the discovery port in the native editor. The user's room may be on the default port.
        press(guest, "Down", "Down", "Return")
        time.sleep(1.8)
        press(guest, "Down", "Return", *str(guest.party.port), "Return", "Escape")
        time.sleep(.5)
        press(guest, "Down", "Return")
        time.sleep(3.4)
        press(guest, "Down", "Down", "Return")
    for client in (host, guest):
        client.wait(lambda: "members 0x03" in membership(client), "join through MULTIPLAYER", 8)


def position(client):
    state = client.call("mission")
    assert state["mission"] and state["ready"] and state["resource_level"] == 0
    assert not state["player"]["invulnerable"] and state["player"]["health"] > 0
    return state["player"]["position"][:3]


def play(client):
    before = position(client)
    client.key("a", .48)
    client.key("w", .62)
    client.key("Mouse1", .36)
    assert math.dist(before, position(client)) > .2


def release(party):
    """Join a live mission three times and check the same host survives both guest departures."""
    host = party.add("Host", host=True, lobby=True)
    guest = party.add("Guest", lobby=True)
    for client in (host, guest):
        client.boot()
        assert not (client.root / "mods/data/bmultiplayer/session.json").exists()
        if party.archives:
            root = client.root / "mods"
            assert {item.name for item in root.iterdir() if item.is_dir()} == {"data"}
            for archive in party.archives:
                assert (root / archive.name).stat().st_size == archive.stat().st_size
        for info in party.manifests.values():
            assert f"mods: started {info['name']} {info['version']}," in client.lines(), info["name"]
    multiplayer(host)
    press(host, "Return")
    time.sleep(1.9)
    press(host, "Return", *str(party.port), "Return", "Down", "Return")
    host.wait(lambda: "members 0x01" in membership(host), "create a server", 7)
    connect(host, guest)
    time.sleep(3)
    press(host, "Return")
    select_mission(host, 0)
    host.wait(lambda: page(host) == "Difficulty", "open difficulty")
    time.sleep(2.5)
    press(host, "Up", "Return")

    def started():
        if page(host) == "FMVPlayer":
            press(host, "Return")
            time.sleep(.7)
        return host.call("mission").get("mission")

    host.wait(started, "start Veblensk", 50)
    guest.logged("multiplayer: restored ", 60)
    guest.logged("multiplayer: regrouped ", 60)
    time.sleep(3)
    for client in (guest, host):
        client.logged("multiplayer: partner ")
        play(client)

    for by_address in (False, True):
        before = position(host)
        restored = guest.lines().count("multiplayer: restored ")
        landings = guest.lines().count("multiplayer: regrouped ")
        quit_mission(guest)
        host.wait(lambda: "members 0x01" in membership(host), "free the guest seat", 8)
        assert "members 0x00" in membership(guest)
        connect(host, guest, by_address)
        guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") > landings, "land again", 50)
        time.sleep(3)
        assert guest.lines().count("multiplayer: restored ") == restored + 1
        assert math.dist(before, position(host)) < .5
        assert math.dist(position(host), position(guest)) < 4
        play(guest)
        print("Guest rejoined the same live mission by " + ("address" if by_address else "discovery"), flush=True)
    quit_mission(host)
    title(guest)
    time.sleep(3.5)
    for client in (host, guest):
        assert "members 0x03" in membership(client), (client.name, membership(client), page(client),
                                                   [s for s in client.lines().splitlines() if "multiplayer:" in s][-12:])
    press(guest, "Return")
    host.wait(lambda: "members 0x01" in membership(host), "leave the room as guest", 8)
    press(host, "Down", "Down", "Return")
    for client in (host, guest):
        client.wait(lambda: "members 0x00" in membership(client), "leave the room")
    print("The host brought both players back to the room and both left", flush=True)
