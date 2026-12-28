"""Exercise the same chat controls a player uses. Inspect only the resulting per-client history."""

import math
import time

from lobby import host_room, join_by_port, press, start_mission


def history(player):
    return player.probe("chat")["history"]


def editor(player, opened):
    player.wait(lambda: player.probe("chat")["editing"] == opened, "open chat" if opened else "close chat", 4)


def type_line(player, text):
    """Use actual SDL text input even at low game frame rates."""
    for char in text:
        key = {" ": "space", "/": "slash", ".": "period"}.get(char, char)
        with player.holding(key):
            time.sleep(.046)
        time.sleep(.046)


def compose(player, line):
    player.key("slash" if line.startswith("/") else "t", .24)
    editor(player, True)
    type_line(player, line.removeprefix("/"))


def send(player, line, local=False):
    compose(player, line)
    player.key("Return", .2)
    editor(player, local)


def received(player, expected):
    def latest():
        lines = history(player)
        return lines[0] if lines and lines[0]["text"].lower() == expected.lower() else None

    return player.wait(latest, "receive " + expected, 4)


def chat_room(party):
    """Both room types can chat, and mission entry never retains an unsubmitted draft."""
    host = party.add("Bravo", host=True, lobby=True)
    host_room(host, party.port)
    guest = party.add("Delta", lobby=True)
    join_by_port(guest, party.port)
    for player in (host, guest):
        if player is host:
            press(player, "Up")  # Close Server stays last.
        press(player, "Up", "Return")
        editor(player, True)
        time.sleep(.35)
        type_line(player, "ready")
        press(player, "Return")
        editor(player, False)
        assert received(player, "ready")["style"] == 0
        press(player, "Down")
        if player is host:
            press(player, "Down")
    host.wait(lambda: len(history(host)) == len(history(guest)) == 2, "share both lines", 4)
    assert history(host) == history(guest) and history(host)[0]["name"] != history(host)[1]["name"]
    compose(guest, "never sent")
    start_mission(host, guest)
    editor(guest, False)
    assert not any(line["text"].lower() == "never sent" for line in history(host))
    print("Both room menus opened chat. Mission entry released the guest's unfinished draft.", flush=True)


def chat(party, ready):
    """Check actual controls, slash parsing, role boundaries and selective delivery in a mission."""
    host = party.add("Bravo", host=True)
    host.enter(0)
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    guest = party.add("Delta")
    guest.join()
    ready(host, guest)
    start = guest.probe()["position"][:3]
    compose(guest, "wasd")
    assert guest.probe("chat")["captured"]
    before = host.probe("gunfire")
    guest.key("Mouse1", .25)
    peer = next(row for row in host.probe()["players"] if row["slot"] == 1)
    assert peer["playing"], ("chat must leave the guest in play", peer)
    after = host.probe("gunfire")
    assert all(after[key] == before[key] for key in ("sounds", "flashes")), (before, after)
    guest.key("Escape", .24)
    editor(guest, False)
    guest.wait(lambda: not guest.probe("chat")["captured"], "release the keyboard", 4)
    assert not guest.probe()["paused"] and not history(host) and not history(guest)
    assert math.dist(start, guest.probe()["position"][:3]) < .08
    send(guest, "cover the door")
    line = received(host, "cover the door")
    assert line["name"].lower() == "[1] delta" and line["style"] == 0
    assert received(guest, "cover the door") == line
    send(host, "/players", local=True)
    assert len(history(host)) == 3 and len(history(guest)) == 1
    type_line(host, "/w 1 copy")
    host.key("Return")
    editor(host, False)
    assert received(host, "copy")["name"].lower() == "to [1] delta"
    assert received(guest, "copy")["name"].lower() == "from [0] bravo"

    send(guest, "/kick 1", local=True)
    assert received(guest, "host only")["style"] == 3
    type_line(guest, "//kick 1")
    guest.key("Return", .2)
    editor(guest, False)
    assert received(host, "/kick 1")["style"] == 0
    assert host.probe()["members"] == 3

    send(guest, "/mute 0", local=True)
    assert received(guest, "muted [0] bravo")["style"] == 3
    send(host, "hidden")
    received(host, "hidden")
    type_line(guest, "/unmute 0")
    guest.key("Return", .2)
    received(guest, "unmuted [0] bravo")
    send(host, "visible")
    received(guest, "visible")
    assert not any(line["text"].lower() == "hidden" for line in history(guest))
    type_line(guest, "/clear")
    guest.key("Return", .2)
    assert not history(guest) and history(host)
    guest.key("Return", .2)
    editor(guest, False)
    print("Squad, whisper, /players, denied /kick, literal slash, mute and local clear passed.", flush=True)

    compose(guest, "unsubmitted")
    guest.probe("stop")
    editor(guest, False)
    assert not history(guest)
    assert not any(line["text"].lower() == "unsubmitted" for line in history(host))
    print("Disconnect discarded the editor and transcript.", flush=True)


def chat_operator(party):
    """A console grant applies only to the current player. Revoke it with a draft on screen."""
    server = party.add("Server", host=True, rules={"role": "dedicated"})
    server.logged("multiplayer: dedicated 127.")
    guest = party.add("Delta")
    guest.boot()
    guest.wait(lambda: guest.probe("lobby")["slot"] == 1, "admit a new player")
    time.sleep(2)
    send(guest, "/start 3 1", local=True)
    received(guest, "dedicated server operator only")
    guest.key("Escape", .24)
    editor(guest, False)
    server.command("op 1")
    guest.wait(lambda: guest.probe("lobby")["operator"], "grant the player control")
    compose(guest, "/start 3 1")
    server.command("deop 1")
    guest.wait(lambda: not guest.probe("lobby")["operator"], "revoke before submission")
    guest.key("Return", .22)
    editor(guest, True)
    guest.wait(lambda: len(history(guest)) == 2, "reject the stale draft", 4)
    received(guest, "dedicated server operator only")
    assert "operator mission action" not in server.lines()
    guest.key("Escape", .2)
    editor(guest, False)
    server.command("op 1")
    guest.wait(lambda: guest.probe("lobby")["operator"], "restore the grant")
    send(guest, "/start 3 1")
    server.logged("operator mission action 1", 10)
    server.logged("dedicated mission 3 difficulty 1", 30)
    guest.join()
    guest.wait(lambda: guest.probe().get("control"), "run the approved mission")
    assert guest.probe()["level"] == 3 and guest.call("mission")["difficulty"] == 1
    print("Manual start denied, stale grant rejected and a fresh /start admitted in the dedicated room.", flush=True)
