#!/usr/bin/env python3
"""Run native campaign scenarios using disposable copies of an existing player profile."""

import argparse
import math
import tempfile
from pathlib import Path
import time

from collection import collection
from combat import contact, explosives, firefight, gestures, gunfire, launch, loadouts, paused_shots, pressure, strikes
from focus import focus
from link import Link, reconnect, replace_host
from lobby import lobby, press
from party import Party
from progression import leave, page, results
from scenery import scenery
from squad import squad
from travel import LEVELS, checkpoint, late, scripts, travel


def ready(host, guest):
    """Wait for the scripted introductions and the guest's catch-up placement."""
    for client in (host, guest):
        client.wait(lambda: client.probe().get("control"), "take control", 30)
    guest.logged("multiplayer: regrouped")
    guest.wait(lambda: all(peer["ready"] and not peer["joining"] for peer in guest.probe()["players"]),
               "finish the baseline")
    time.sleep(2.2)  # The raise animation still owns the weapon when the controller returns.


def rescue(host, guest):
    """Interrupt a rescue, watch the other camera and recover movement and live fire."""
    ready(host, guest)
    hero = guest.probe()
    assert .76 < math.dist(host.probe()["position"][:3], hero["position"][:3]) < 2.4
    guest.probe("down")
    guest.wait(lambda: guest.probe()["state"] in (2, 3), "start the fall")
    host.key("f", .8)
    time.sleep(.4)
    assert guest.probe()["rescue"] == 0
    guest.wait(lambda: guest.probe()["spectating"] == 0, "spectate the host", 8)
    host.key("f", 3.2)
    guest.wait(lambda: guest.probe()["control"], "regain control", 5)
    before = guest.probe()
    assert before["state"] == 0 and before["health"] > 0 and before["player"] == hero["player"]
    assert not before["paused"] and before["filter"] != 9 and before["spectating"] != 0
    guest.key("w", 1.5)
    guest.key("Mouse1", .55)
    after = guest.probe()
    assert math.dist(before["position"][:3], after["position"][:3]) > .2
    assert after["rounds"] < before["rounds"]
    print(f"Revived guest fired {before['rounds'] - after['rounds']} rounds", flush=True)


def outcome(host, guest):
    """Wipe the party, retry once, then check who can finish the mission."""
    players = host.probe()["players"]
    guest.probe("down")
    time.sleep(.6)
    host.probe("down")
    for client in (host, guest):
        client.wait(lambda: client.probe().get("failed"), "fail the mission", 12)
        client.wait(lambda: client.call("pages").get("current") == "MissionFailed", "show the failure page")
    # Let the failure banner finish. The guest has only Quit enabled. Leave
    # its confirmation open while the host restarts from the actual menu.
    time.sleep(4.6)
    guest.key("Return")
    guest.wait(lambda: page(guest) == "ConfirmWarning", "open the guest's quit dialog", 6)
    assert page(host) == "MissionFailed"
    host.key("Return")
    host.wait(lambda: page(host) == "ConfirmWarning", "open the restart dialog", 6)
    time.sleep(1.9)
    press(host, "Up", "Return")
    guest.wait(lambda: guest.lines().count("multiplayer: restored ") >= 2, "reload the guest", 45)
    guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") >= 2, "regroup again", 32)
    for client in (host, guest):
        state = client.probe()
        assert state["state"] == 0 and not state["failed"]
        assert len(players) == len(state["players"]) == 2
        for old, new in zip(players, state["players"]):
            assert new["slot"] == old["slot"] and new["load"] == (old["load"] + 1) % 256
    guest.wait(lambda: guest.probe().get("control") and not page(guest), "dismiss the guest's pending dialog")
    time.sleep(2.2)
    rounds = guest.probe()["rounds"]
    guest.key("Mouse1", .48)
    assert guest.probe()["rounds"] < rounds
    guest.probe("complete")
    time.sleep(.8)
    assert not guest.probe()["ending"] and not host.probe()["ending"]
    host.probe("complete")
    for client in (host, guest):
        client.wait(lambda: client.probe().get("ending"), "follow the host's mission outcome")
    print("Wipe, single retry and host completion passed", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--runner", type=Path, default=Path(__file__).resolve().parents[3] / "bRunner")
    parser.add_argument("--mods", type=Path, required=True, help="staging directory built with BMULTIPLAYER_BUILD_SCENARIOS")
    parser.add_argument("--game", type=Path, help="retail disc image, defaults to bRunner/run/game.iso")
    parser.add_argument("--profiles", type=Path, help="storage to copy, defaults to bRunner/run/storage")
    parser.add_argument("--gameplay", action="store_true", help="load the local Gameplay+ multiplayer build")
    parser.add_argument("--scenario", choices=("recovery", "lobby", "launch", "explosives", "gestures", "strike", "firefight", "contact", "pressure", "gunfire", "pause", "loadouts", "scenery", "compound",
                                               "travel", "checkpoint", "scripts", "late", "quit", "abandon", "results", "wait", "collection", "link", "replacement", "focus", "squad"), default="recovery")
    parser.add_argument("--level", type=int, choices=tuple(LEVELS), default=3, help="level for the travel scenario")
    args = parser.parse_args()
    if not __debug__:
        parser.error("run with Python assertions enabled")
    runner = args.runner.resolve()
    disc = (args.game or runner / "run/game.iso").resolve()
    profiles = (args.profiles or runner / "run/storage").resolve()
    with tempfile.TemporaryDirectory(prefix="coop-test-") as root:
        with Party(Path(root), runner, args.mods.resolve(), disc, profiles, args.gameplay) as party:
            if args.scenario == "lobby":
                lobby(party)
                return
            host = party.add("Host", host=True)
            if args.scenario == "squad":
                squad(party, host, ready)
                return
            if args.scenario == "collection":
                collection(party, host)
                return
            if args.scenario in ("scenery", "compound"):
                scenery(party, host, args.scenario == "compound")
                return
            level = args.level if args.scenario == "travel" else 3
            if args.scenario in ("strike", "firefight", "contact", "loadouts", "gestures", "explosives"):
                level = 0
            elif args.scenario == "pressure":
                level = 1
            host.enter(level)
            if args.scenario == "link":
                with Link(party.port) as link:
                    guest = party.add("Guest", port=link.port)
                    guest.join()
                    ready(host, guest)
                    reconnect(host, guest, link)
                return
            guest = party.add("Guest")
            guest.join()
            if args.scenario == "recovery":
                rescue(host, guest)
                outcome(host, guest)
            elif args.scenario == "focus":
                ready(host, guest)
                focus(host, guest)
            elif args.scenario == "replacement":
                ready(host, guest)
                replace_host(party, host, guest)
            elif args.scenario in ("quit", "abandon"):
                ready(host, guest)
                leave(host, guest, args.scenario == "abandon")
            elif args.scenario in ("results", "wait"):
                ready(host, guest)
                results(host, guest, args.scenario == "results")
            elif args.scenario == "travel":
                ready(host, guest)
                travel(host, guest, level)
            elif args.scenario == "checkpoint":
                ready(host, guest)
                checkpoint(host, guest)
            elif args.scenario == "late":
                ready(host, guest)
                late(party, host, guest, ready)
            elif args.scenario == "scripts":
                ready(host, guest)
                scripts(host, guest)
            elif args.scenario == "pause":
                ready(host, guest)
                paused_shots(host, guest)
            elif args.scenario == "loadouts":
                ready(host, guest)
                loadouts(host, guest)
            elif args.scenario == "pressure":
                ready(host, guest)
                pressure(host, guest)
            elif args.scenario == "contact":
                ready(host, guest)
                contact(host, guest)
            elif args.scenario == "explosives":
                ready(host, guest)
                explosives(host, guest)
            elif args.scenario == "gestures":
                ready(host, guest)
                gestures(host, guest)
            elif args.scenario == "firefight":
                ready(host, guest)
                firefight(host, guest)
            elif args.scenario == "strike":
                ready(host, guest)
                strikes(host, guest)
            elif args.scenario in ("launch", "gunfire"):
                ready(host, guest)
                ally = party.add("Ally")
                ally.join()
                ready(host, ally)
                if args.scenario == "gunfire":
                    gunfire(host, guest, ally)
                    return
                launch(guest, (host, ally))
                launch(host, (guest, ally), "BG1_GRL")
                launch(ally, (host, guest), "BG1_RPG")


if __name__ == "__main__":
    main()
