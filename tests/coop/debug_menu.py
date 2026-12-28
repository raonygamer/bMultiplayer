"""Drive F7 with real key events, then test authority independently through the local tools."""

import time

from lobby import join_by_port


def workspace(player):
    return player.probe("debug_menu")


def debug_menu(party, ready):
    """Ordinary launches never open F7. Guests lose even a previously open workspace."""
    plain = party.add("Plain", lobby=True)
    plain.boot()
    time.sleep(1)
    before = workspace(plain)["scenes"]
    for key in ("F7", "F4"):
        plain.key(key, .3)
        state = workspace(plain)
        assert not state["workspace"] and state["scenes"] == before, state
    plain.close()

    host = party.add("Host", host=True, cheats=True)
    host.enter(0)
    host.key("F7", .3)
    assert workspace(host)["editing"]
    host.key("F7", .3)
    assert not workspace(host)["editing"]
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]

    guest = party.add("Guest", lobby=True, cheats=True)
    guest.boot()
    time.sleep(1)
    guest.key("F7", .3)
    assert workspace(guest)["editing"]
    guest.key("F4", .3)
    state = workspace(guest)
    assert state["workspace"] and not state["editing"], state
    assert guest.call("player", action="endless", enabled=True)["ok"]
    assert workspace(guest)["endless"]
    join_by_port(guest, party.port)
    guest.boot()
    guest.logged("multiplayer: restored ", 50)
    ready(host, guest)
    state = workspace(guest)
    assert state["guest"] and not state["workspace"] and not state["endless"], state
    before = state["scenes"]
    for key in ("F7", "F4", "F7"):
        guest.key(key, .3)
        state = workspace(guest)
        assert not state["editing"] and not state["workspace"] and state["scenes"] <= before, state
    host.key("F7", .3)
    assert workspace(host)["editing"]
    host.key("F7", .3)
    print("F7 required --cheats. Joining closed the guest workspace and cleared endless ammo. Host still had F7.", flush=True)
    local_changes(host, guest)
    # A held toggle must not reopen the workspace as soon as authority changes.
    with guest.holding("F7"):
        time.sleep(.3)
        guest.probe("stop")
        guest.wait(lambda: not workspace(guest)["guest"], "return to offline play")
        time.sleep(.4)
        assert not workspace(guest)["workspace"]
    time.sleep(.25)
    guest.key("F7", .3)
    assert workspace(guest)["editing"]
    print("Leaving restored F7 only on a fresh key press", flush=True)


def local_changes(host, guest):
    """A guest with local write access still cannot grant health, weapons or damage."""
    slot = guest.probe("lobby")["slot"]
    full = guest.probe()["health"]
    assert guest.call("player", action="invulnerable", enabled=True)["ok"]
    assert host.probe("hurt", slot=slot, amount=220.)["ok"]
    guest.wait(lambda: guest.probe()["health"] == full - 220, "apply damage against invulnerability", 4)
    assert guest.call("player", action="heal")["ok"]
    assert guest.call("player", action="health", fraction=1.)["ok"]
    assert guest.call("player", action="endless", enabled=True)["ok"]
    time.sleep(.5)
    assert guest.probe()["health"] == full - 220
    assert guest.call("player", action="weapon", weapon="BG1_MGN", rounds=450)["ok"]
    guest.wait(lambda: guest.call("mission")["player"].get("weapon") == "BG1_MGN"
               and not guest.call("mission")["player"].get("switching", True)
               and guest.probe()["animation"] == 0 and guest.probe().get("weapon_state") == 0,
               "raise locally injected revolver", 8)
    weapon = guest.probe("rewards")["weapon"]
    stock = host.probe("balance", slot=slot)
    assert all(gun[0] != weapon for gun in stock["slots"])
    assert not guest.probe()["can_predict"]
    before = host.probe("gunfire")
    guest.key("Mouse1", .32)
    assert guest.probe("trigger", weapon=weapon)["sent"]
    guest.wait(lambda: guest.probe()["confirmed"], "resolve the unauthorized trigger", 4)
    after = host.probe("gunfire")
    for field in ("sounds", "flashes"):
        assert after[field] == before[field], (field, after)
    balance = host.probe("balance", slot=slot)
    for field in ("slots", "ammo", "packs"):
        assert stock[field] == balance[field], (field, balance)
    assert host.probe("hurt", slot=slot, amount=100.)["ok"]
    guest.wait(lambda: guest.probe()["health"] == full - 320, "preserve the original wound", 4)
    print("The server kept both wounds and the original loadout after local overrides and an unissued fire request", flush=True)
