"""Follow BLACK's actual menu flow on an isolated test network."""

import math
import time


def press(client, *keys):
    for key in keys:
        client.key(key, .12)


def pause_game(host):
    """Esc is private. Confirm PAUSE GAME to stop the shared simulation."""
    host.key("Escape")
    host.wait(lambda: host.call("pages").get("current") == "PauseMenu", "open host menu", 6)
    time.sleep(.9)
    assert not host.probe()["paused"]
    press(host, "Down", "Return")
    host.wait(lambda: host.probe()["paused"], "pause the mission", 6)
    time.sleep(.9)


def regroup(host, guest):
    """Check both player controllers after the real pause button requests a landing."""
    from inventory import collect_kit

    def heading(client, partner):
        here = client.probe()["position"]
        there = partner.probe()["position"]
        return math.atan2(there[0] - here[0], there[2] - here[2])

    def facing(client, partner):
        yaw = client.call("mission")["camera"]["heading"]
        return abs(math.remainder(yaw - heading(client, partner), math.tau)) < .04

    guest.wait(lambda: facing(guest, host), "face the host after the first landing", 5)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    for client, other in ((guest, host), (host, guest)):
        collect_kit(host, client)
        full = client.probe()["health"]
        if client is guest:
            slot = guest.probe("lobby")["slot"]
            assert host.probe("hurt", slot=slot, amount=full * .65)["ok"]
        else:
            assert host.call("player", action="health", fraction=.35)["ok"]
        client.wait(lambda: client.probe()["health"] < full, "receive the server wound", 4)
        wounded = client.probe()
        assert wounded["health_packs"] > 0
        before = client.lines().count("multiplayer: regrouped ")
        local = client.probe("kit-effects")["calls"]
        remote = other.probe("kit-effects")["calls"]
        # H must still reach BLACK while a teammate is available for regroup.
        press(client, "h")
        remaining = wounded["health_packs"] - 1
        client.wait(lambda: client.probe()["health_packs"] == remaining,
                    "spend one health pack with H while regroup is available", 4)
        if client is guest:
            host.wait(lambda: host.probe("balance", slot=slot)["packs"] == remaining,
                      "charge the guest for treatment", 4)
        expected = min(full, math.sqrt(wounded["health"] ** 2 + .5 * full ** 2))
        client.wait(lambda: abs(client.probe()["health"] - expected) < .001,
                    "apply the same carried kit as BLACK", 4)
        assert client.probe("kit-effects")["calls"] == [local[0], *(value + 1 for value in local[1:4]), *local[4:]]
        assert other.probe("kit-effects")["calls"] == remote
        assert client.lines().count("multiplayer: regrouped ") == before
        client.look(math.remainder(heading(client, other) + math.pi, math.tau))
        assert not facing(client, other)
        press(client, "Escape")
        client.wait(lambda: client.call("pages")["current"] == "PauseMenu", "open pause")
        time.sleep(.9)
        if client is host:
            press(client, "Down")  # Skip PAUSE GAME.
        press(client, "Down", "Down")
        start = time.monotonic()
        press(client, "Return")
        client.wait(lambda: client.lines().count("multiplayer: regrouped ") > before,
                    "request regroup from the pause menu", 8)
        assert time.monotonic() - start >= 1.0
        client.wait(lambda: not client.probe()["paused"] and facing(client, other),
                    "face the teammate after resuming", 5)
        before = client.lines().count("multiplayer: regrouped ")
        key = ("Control_L", "k") if client is guest else "j"
        if client is guest:
            # Neither the old default nor a lone member of the chord should regroup.
            client.key("j", 1.25)
            client.key("k", 1.25)
        client.key(key, .55)
        assert client.lines().count("multiplayer: regrouped ") == before
        client.look(math.remainder(heading(client, other) + math.pi, math.tau))
        client.key(key, 2.25)
        assert client.lines().count("multiplayer: regrouped ") == before + 1
        client.wait(lambda: facing(client, other), "face the teammate after holding regroup", 3)
        print(f"{client.name} regrouped by menu and {key}, facing {other.name}", flush=True)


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


def host_room(host, port):
    """Host a campaign using the native room editor."""
    open_lobby(host)
    press(host, "Return")
    time.sleep(1.6)
    press(host, "Down", "Down", "Return", *str(port), "Return", "Up", "Up")
    press(host, "Return")
    host.wait(lambda: host.probe()["members"] == 1, "create the room", 6)
    assert host.probe("lobby")["port"] == port


def create(party):
    host = party.add("Host", host=True, lobby=True)
    host_room(host, party.port)
    return host


def revision(party, other):
    """Discover the other retail revision and show why it cannot be joined."""
    host = create(party)
    guest = party.add("Guest", lobby=True, disc=other)
    open_lobby(guest)
    browse(guest)
    offers = guest.wait(lambda: guest.probe("lobby")["offers"], "discover the other release", 7)
    assert len(offers) == 1 and offers[0]["different"], offers
    time.sleep(2)
    press(guest, "Return")
    direct(guest)
    guest.wait(lambda: guest.probe("lobby").get("admission") == "DIFFERENT REGION", "explain mismatch", 6)
    assert guest.probe()["members"] == 0 and host.probe()["members"] == 1
    host.close()
    guest.wait(lambda: guest.probe("lobby").get("admission") == "NO RESPONSE", "age out the reply", 9)
    print("Different release identified on LAN and direct join, seat free, stale response expired", flush=True)


def browse(guest):
    """Use the room's own discovery port without contacting an unrelated game."""
    press(guest, "Down", "Down", "Return")
    time.sleep(1.8)
    press(guest, "Down", "Return", *str(guest.party.port), "Return", "Escape")
    time.sleep(.5)
    press(guest, "Down", "Return")


def direct(guest, port=None):
    """Enter the loopback address with the keyboard."""
    time.sleep(1.8)
    press(guest, "Return", *"127", "period", "0", "period", "0", "period", "1", "Return", "Down")
    if port is not None:
        press(guest, "Return", *str(port), "Return")
    press(guest, "Down", "Return")


def join_by_port(guest, port):
    """Use the direct entry page, including a custom port, from the title menu."""
    open_lobby(guest)
    press(guest, "Down", "Down", "Return")
    direct(guest, port)
    guest.wait(lambda: guest.probe()["members"] == 3, "join the new host", 8)
    time.sleep(3)


def discover(party):
    """Join a room through the title menu and the LAN server list."""
    host = create(party)
    guest = party.add("Guest", lobby=True)
    open_lobby(guest)
    browse(guest)
    guest.wait(lambda: guest.probe("lobby")["offers"], "discover the room", 7)
    time.sleep(3.2)  # Exercise multiple LAN and loopback discovery rounds.
    offers = guest.probe("lobby")["offers"]
    assert len(offers) == 1 and not offers[0]["full"], offers
    press(guest, "Return")
    guest.wait(lambda: guest.probe()["members"] == 3, "connect by discovery", 6)
    time.sleep(3.5)
    return host, guest


def wait_for_host(host, guest):
    """Hold both players past the title's idle film timer."""
    deadline = time.monotonic() + 55
    while time.monotonic() < deadline:
        for client in (host, guest):
            current = client.call("pages").get("current", "")
            assert current.lower().startswith("blacktitlemenu"), (client.name, current)
            state = client.probe("lobby")
            assert state["members"] == 3 and not state["attract"], (client.name, state)
            assert not any(f["name"] == "Attr" and f["playing"] for f in client.call("films")), client.name
        time.sleep(1)


def configured(party):
    """A session from disk goes straight to the room after selecting a profile."""
    host = party.add("Host", host=True)
    guest = party.add("Guest")
    for client in (host, guest):
        client.boot()
        client.wait(lambda: client.probe()["members"] == 3, "meet in the configured room")
    wait_for_host(host, guest)
    start_mission(host, guest)
    print("Configured players waited past the demo and loaded together", flush=True)


def idle(party):
    """An open room suppresses the idle film until the player leaves."""
    host, guest = discover(party)
    wait_for_host(host, guest)
    press(guest, "Up", "Return")
    host.wait(lambda: host.probe()["members"] == 1, "release the guest", 6)
    time.sleep(2)
    press(guest, "Escape")
    guest.wait(lambda: any(f["name"] == "Attr" and f["playing"] for f in guest.call("films")),
               "restore the idle film after leaving MULTIPLAYER", 65)
    assert host.call("pages")["current"].lower().startswith("blacktitlemenu")
    print("Room stayed open and the title demo resumed only after leaving", flush=True)


def protected_room(party, public):
    """Create a loopback room through the menus and copy its server link or private invite."""
    from clipboard import copied

    host = party.add("Host", host=True, lobby=True)
    open_lobby(host)
    press(host, "Return", "Down", "Left" if public else "Right")
    press(host, "Down", "Return", *str(party.port), "Return", "Down")
    press(host, "Return", *"127", "period", "0", "period", "0", "period", "1", "Return")
    press(host, "Down", "Return")
    host.wait(lambda: host.probe()["members"] == 1, "open a protected room", 6)
    press(host, "Down", "Down", "Return")
    time.sleep(.35)
    link = copied(host)
    kind = "server" if public else "invite"
    assert link.startswith(f"black://{kind}/127.0.0.1:{party.port}/")
    key, marker, secret = link.rsplit("/", 1)[1].partition("#")
    assert len(key) == 64 and bool(marker) == bool(secret) == (not public)
    return host, link


def link_entry(party, name):
    """Open the paste action on an independent installation."""
    guest = party.add(name, lobby=True)
    open_lobby(guest)
    press(guest, "Down", "Down", "Down")
    return guest


def invitations(party, public=False):
    """Use the real menu, clipboard and two installations without a session file."""
    from clipboard import paste

    host, link = protected_room(party, public)
    secret = link.partition("#")[2]
    guest = link_entry(party, "Guest")
    for bad in (link[:-1], "x" * 161):
        paste(guest, bad)
        assert not guest.probe()["members"] and host.probe()["members"] == 1
    paste(guest, link)

    def together():
        return guest.probe()["members"] == host.probe()["members"] == 3

    guest.wait(together, "join by clipboard", 8)
    label = "a public server link" if public else "a private invite"
    print(f"Copied {label}, rejected two invalid pastes and admitted the guest", flush=True)

    press(host, "Down", "Return")  # Manage Squad after Copy Invite.
    press(host, "Down", "Down", "Return")  # Screen Share, local radio, guest.
    press(host, "Up", "Return", "Down", "Return")  # Ban, then confirm.
    guest.wait(lambda: guest.probe("lobby").get("admission") == "BANNED BY HOST", "display a ban", 7)
    bans = host.root / "mods/data/bmultiplayer/bans.txt"
    assert host.probe()["members"] == 1 and len(bans.read_text().split("\t")[0]) == 64
    press(host, "Return", "Return", "Down", "Return")
    assert not bans.read_text()
    press(guest, "Return")
    paste(guest, link, ("Control_L", "v"))
    guest.wait(together, "rejoin after the ban was lifted", 8)
    for client in (host, guest):
        assert link not in client.lines()
        if secret:
            assert secret not in client.lines()
    print("Banned the guest, lifted the ban and rejoined with Ctrl+V", flush=True)


def lobby(party):
    """Create, discover, leave and rejoin by address without session configuration."""
    host, guest = discover(party)
    press(guest, "Up", "Return")
    host.wait(lambda: host.probe()["members"] == 1, "release the slot", 5)
    assert guest.probe()["members"] == 0
    time.sleep(2)
    press(guest, "Down", "Down", "Return")
    time.sleep(2.5)
    # A hover used to move the address cursor past the end of the port,
    # then write the old address into PORT on cancel.
    press(guest, "Return", *"12700000")
    # BLACK centers the 800 x 450 viewport in the 800 x 600 test window.
    address_y, port_y = 165, 185
    guest.point(180, port_y)
    press(guest, "Escape")
    guest.point(180, address_y)
    press(guest, "Mouse1", *"127", "period", "0", "period", "0", "period", "2", "BackSpace", "1")
    guest.point(180, port_y)
    press(guest, "Return", "Down", "Down", "Return")
    guest.wait(lambda: guest.probe()["members"] == 3, "rejoin by address on the original port", 6)
    assert guest.probe()["slot"] == 1
    time.sleep(3)
    start_mission(host, guest)
    print(f"LAN, direct entry and co-op mission {host.probe()['level']} passed", flush=True)
