"""Follow BLACK's actual menu flow on an isolated test network."""

import time


def press(client, *keys):
    for key in keys:
        client.key(key, .12)


def open_lobby(client):
    client.boot()
    time.sleep(2)  # Wait for BLACK's title movie to release input.
    assert client.call("pages")["current"].lower().startswith("blacktitlemenu")
    assert client.probe()["members"] == 0
    press(client, "Down", "Return")
    time.sleep(1.6)


def start_mission(host, guest):
    press(host, "Return")
    host.wait(lambda: host.call("pages").get("current") == "MissionModeSelect", "open mission select")
    time.sleep(1.9)
    press(host, "Return")
    host.wait(lambda: host.call("pages").get("current") == "Difficulty", "open difficulty")
    time.sleep(2)
    press(host, "Return")
    # Some profiles enter an FMV. Skip it as soon as the title accepts input.
    for _ in range(22):
        time.sleep(.95)
        if host.call("mission").get("mission"):
            break
        press(host, "Return")
    guest.logged("multiplayer: restored ", 65)
    for client in (host, guest):
        client.wait(lambda: client.probe().get("control"), "take control", 40)
    guest.logged("multiplayer: regrouped")
    assert host.probe()["members"] == guest.probe()["members"] == 3
    assert host.probe()["level"] == guest.probe()["level"]


def lobby(party):
    """Create, discover, leave and rejoin by address without session configuration."""
    host = party.add("Host", host=True, lobby=True)
    open_lobby(host)
    press(host, "Return")
    time.sleep(1.4)
    press(host, "Down", "Return")
    host.wait(lambda: host.probe()["members"] == 1, "create the room", 6)
    assert host.probe("lobby")["port"] == 45410

    guest = party.add("Guest", lobby=True)
    open_lobby(guest)
    press(guest, "Down", "Return")
    guest.wait(lambda: guest.probe("lobby")["offers"], "discover the room", 7)
    time.sleep(3.2)  # Exercise multiple LAN and loopback discovery rounds.
    offers = guest.probe("lobby")["offers"]
    assert len(offers) == 1 and not offers[0]["full"], offers
    press(guest, "Down", "Down", "Return")
    guest.wait(lambda: guest.probe()["members"] == 3, "connect by discovery", 6)
    time.sleep(3.5)
    press(guest, "Return")
    host.wait(lambda: host.probe()["members"] == 1, "release the slot", 5)
    assert guest.probe()["members"] == 0
    time.sleep(2)
    press(guest, "Down", "Down", "Return")
    time.sleep(1.6)
    press(guest, "Return", *"127000000001", "Return", "Down", "Down", "Return")
    guest.wait(lambda: guest.probe()["members"] == 3, "rejoin by address", 6)
    assert guest.probe()["slot"] == 1
    time.sleep(3)
    start_mission(host, guest)
    print(f"LAN, direct entry and co-op mission {host.probe()['level']} passed", flush=True)
