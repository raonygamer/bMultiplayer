#!/usr/bin/env python3
"""Run native campaign scenarios using disposable player profiles."""

import argparse
import math
import tempfile
from pathlib import Path
import time

from career import career
from chat import chat, chat_operator, chat_room, protected_chat
from collection import collection, missed_intel
from combat import body_contact, contact, crowded_focus, delayed_death, equipment_sounds, explosives, firefight, gestures, grip_loss, gunfire, loadouts, magazines, ordnance, paused_shots, pressure, recoil, retarget, soldier, split_focus, strikes, suppressors, switch_recovery, voices
from debug_menu import debug_menu
from dedicated import capacity, console, correction, dedicated, dedicated_crossings, locomotion, moderation, operator, patrol, regroup_policy, rotation
from focus import focus
from inventory import busy_pool, enemy_loot, full_drops, full_pouch, interrupted_drop, inventory, readmission, retained, seat_change, shared_pickups, slope_drop, throwing, tivliz_pickup
from link import Link, reconnect, replace_host, silence
from lobby import configured, idle, invitations, lobby, press, regroup, revision
from party import Party
from progression import leave, page, paused_join, results, street
from radio import radio
from release import release
from rules import dedicated_duel, dedicated_kits, falling_objects, player_hits, server_rules, wounds
from scenery import breach, scenery, vehicle
from squad import full_room, spectator, squad, squad_story, team_rescue
from story import black_ops, campaign, first_run, story
from targeting import equal_range, fallen_focus, replacement
from town import town, town_pickups
from travel import LEVELS, activate, boundary_loss, checkpoint, door_assist, door_regroup, enter, late, partner_crossings, passages, reentry, scripts, settled, squad_fall, travel, wait_at_door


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


def wipe(host, guest, *others, link=None):
    """Bring every teammate down and leave one guest's confirmation open."""
    for player in (*others, guest, host):
        player.probe("down")
        time.sleep(.6)
    for client in (host, guest, *others):
        client.wait(lambda: client.probe().get("failed"), "fail the mission", 12)
        client.wait(lambda: client.call("pages").get("current") == "MissionFailed", "show the failure page")
    # Let the failure banner finish. The guest has only Quit enabled. Leave
    # its confirmation open while the host restarts from the actual menu.
    time.sleep(4.6)
    guest.key("Return")
    guest.wait(lambda: page(guest) == "ConfirmWarning", "open the guest's quit dialog", 6)
    assert page(host) == "MissionFailed"
    if link:
        link.block = "world"
    host.key("Return")


def continuation(party, host, guest, link=None):
    """A late joiner has no local checkpoint when the host chooses Continue."""
    ready(host, guest)
    for unit in (1, 2):
        activate(host, guest, unit)
        wait_at_door(host, guest, unit)
        enter(guest, 2, unit + 1)
        for client in (host, guest):
            client.wait(lambda: settled(client, unit + 1), f"reach unit {unit + 1}", 18)
    latecomer = party.add("Late", port=link.port if link else None)
    latecomer.join()
    ready(host, latecomer)
    players = host.probe()["players"]
    assert len(players) == 3 and all(p["unit"] == 3 for p in players)
    wipe(host, guest, latecomer, link=link)
    host.logged("multiplayer: mission request 16", limit=8)
    for client in (host, guest, latecomer):
        client.wait(lambda: settled(client, 2) and not page(client), "continue at the host's checkpoint", 42)
    if link:
        assert link.filtered and link.dropped and link.duplicates
        assert "multiplayer: applying retry" not in latecomer.lines()
        link.block = None
    time.sleep(3)
    for client in (host, guest, latecomer):
        received = client.probe()["players"]
        assert len(received) == len(players)
        for old, new in zip(players, received):
            assert new["unit"] == 2 and new["slot"] == old["slot"] and new["load"] == (old["load"] + 1) % 256
        if client is not host:
            assert .7 < math.dist(client.probe()["position"][:3], host.probe()["position"][:3]) < 8
        # A regroup can put a teammate directly in the reticle. BLACK blocks friendly fire.
        client.look(client.call("mission")["camera"]["heading"], .87)
        rounds = client.probe()["rounds"]
        client.key("Mouse1", .4)
        assert client.probe()["rounds"] < rounds
    print("Host, original guest and late joiner continued together and fired in unit two", flush=True)


def outcome(host, guest):
    """Wipe the party, retry once, then check who can finish the mission."""
    players = host.probe()["players"]
    wipe(host, guest)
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
    parser.add_argument("--mods", type=Path, nargs="+", required=True,
                        help="one staging directory or explicit .bpack/.bmod files, build with BMULTIPLAYER_BUILD_SCENARIOS except for release")
    parser.add_argument("--game", type=Path, help="retail disc image, defaults to bRunner/run/game.iso")
    parser.add_argument("--other-game", type=Path, help="other retail release, for the revision scenario")
    parser.add_argument("--profiles", type=Path, help="storage to copy, defaults to bRunner/run/storage")
    parser.add_argument("--guest-fps", type=int, choices=range(10, 31), default=30, help="limit guest frame rates independently of the 30 FPS host")
    scenarios = (
        "dedicated", "dedicated-capacity", "public-capacity", "moderation", "dedicated-console", "dedicated-op", "dedicated-duel", "dedicated-kits", "magazines", "dedicated-patrol", "dedicated-rotation", "dedicated-finale", "locomotion", "correction", "radio", "dedicated-radio", "radio-activation", "radio-room", "radio-spectator", "chat", "chat-room", "chat-operator", "invite-chat", "public-chat", "debug-menu", "regroup-delay", "regroup-off", "recovery", "rules", "breach", "vehicle", "player-hits", "wounds", "falling-objects", "inventory", "shared-pickups", "drops", "interrupted-drop", "retained", "readmission", "seat-change", "team-rescue", "spectator", "continuation", "retry-loss", "idle", "configured", "lobby", "invitations", "revision", "release",
        "regroup", "full-pouch", "launch", "grenades", "explosives", "blast-loss", "debris", "gestures", "recoil", "equipment-sounds", "grip-loss", "soldier", "strike",
        "respawn", "credit", "firefight", "retarget", "enemy-loot", "host-loot", "protected-drop", "contact", "pressure", "gunfire", "pause", "pause-join", "loadouts", "voices", "squad-voices", "suppressors", "switch-recovery", "scenery",
        "compound", "travel", "passages", "reentry", "campaign", "campaign-link", "career", "career-campaign", "first-run", "story", "waves", "demolition", "black-ops", "street", "town", "town-pickups", "tivliz-pickup",
        "finish", "crossing", "checkpoint", "checkpoint-guest", "boundary-loss", "door-regroup", "squad-fall", "scripts", "late", "quit", "abandon", "results", "wait",
        "collection", "missed-intel", "link", "silence", "replacement", "focus", "squad", "full-room", "squad-story", "door-assist",
        "invite-link", "public-link", "partner-crossings", "full-drops", "busy-pool", "split-focus", "equal-range", "recycled-focus", "fallen-host", "fallen-guest", "crowded-focus", "dedicated-crossings", "slope-drop", "squad-crossings", "squad-focus", "public-lobby", "body-contact",
    )
    parser.add_argument("--scenario", choices=scenarios, default="recovery")
    parser.add_argument("--level", type=int, choices=tuple(LEVELS), default=3, help="level for travel, story, reentry or passages")
    args = parser.parse_args()
    if not __debug__:
        parser.error("run with Python assertions enabled")
    runner = args.runner.resolve()
    disc = (args.game or runner / "run/game.iso").resolve()
    profiles = (args.profiles or runner / "run/storage").resolve()
    with tempfile.TemporaryDirectory(prefix="coop-test-") as root:
        with Party(Path(root), runner, [path.resolve() for path in args.mods], disc, profiles, args.guest_fps,
                   release=args.scenario == "release") as party:
            if party.release:
                release(party)
                return
            if args.scenario in ("regroup-delay", "regroup-off"):
                regroup_policy(party, args.scenario == "regroup-delay")
                return
            movement = {"locomotion": "lan", "invite-link": "invite", "public-link": "public"}
            if args.scenario in movement:
                locomotion(party, movement[args.scenario])
                return
            if args.scenario in ("radio", "dedicated-radio", "radio-activation", "radio-room", "radio-spectator"):
                radio(party, ready, args.scenario)
                return
            if args.scenario == "chat":
                chat(party, ready)
                return
            if args.scenario in ("invite-chat", "public-chat"):
                protected_chat(party, public=args.scenario == "public-chat")
                return
            if args.scenario == "chat-operator":
                chat_operator(party)
                return
            if args.scenario == "chat-room":
                chat_room(party)
                return
            if args.scenario == "debug-menu":
                debug_menu(party, ready)
                return
            if args.scenario == "correction":
                correction(party)
                return
            if args.scenario == "magazines":
                magazines(party)
                return
            if args.scenario in ("dedicated-crossings", "squad-crossings"):
                dedicated_crossings(party, 8 if args.scenario == "squad-crossings" else 4)
                return
            if args.scenario == "dedicated-patrol":
                patrol(party)
                return
            if args.scenario in ("dedicated-rotation", "dedicated-finale"):
                rotation(party, args.scenario == "dedicated-finale")
                return
            if args.scenario in ("dedicated-capacity", "public-capacity"):
                capacity(party, args.scenario == "public-capacity")
                return
            if args.scenario == "moderation":
                moderation(party)
                return
            if args.scenario == "dedicated-op":
                operator(party)
                return
            if args.scenario == "dedicated-console":
                console(party)
                return
            if args.scenario == "dedicated":
                dedicated(party)
                return
            if args.scenario == "dedicated-kits":
                dedicated_kits(party)
                return
            if args.scenario == "dedicated-duel":
                dedicated_duel(party)
                return
            if args.scenario == "falling-objects":
                falling_objects(party, ready)
                return
            if args.scenario in ("vehicle", "breach"):
                (vehicle if args.scenario == "vehicle" else breach)(party, ready)
                return
            if args.scenario == "player-hits":
                player_hits(party, ready)
                return
            if args.scenario == "wounds":
                wounds(party, ready)
                return
            if args.scenario == "rules":
                server_rules(party, ready)
                return
            if args.scenario == "revision":
                if not args.other_game or not args.other_game.is_file():
                    parser.error("--scenario revision requires --other-game with the other release")
                revision(party, args.other_game.resolve())
                return
            if args.scenario in ("career", "career-campaign"):
                career(party, ready, args.scenario == "career-campaign")
                return
            if args.scenario == "first-run":
                first_run(party, ready)
                return
            if args.scenario == "campaign":
                campaign(party, ready)
                return
            if args.scenario == "campaign-link":
                with Link(party.port) as link:
                    campaign(party, ready, link)
                return
            if args.scenario == "full-room":
                full_room(party, ready)
                return
            if args.scenario == "configured":
                configured(party)
                return
            if args.scenario == "idle":
                idle(party)
                return
            if args.scenario in ("invitations", "public-lobby"):
                invitations(party, public=args.scenario == "public-lobby")
                return
            if args.scenario == "lobby":
                lobby(party)
                return
            # The guest fights every wave at melee distance. Keep hostile AI live and use the
            # server damage rule since client-side invulnerability cannot protect a guest.
            modes = {"waves": {"enemy_count": 2, "enemy_damage": .25}, "shared-pickups": {"exclusive_pickups": False},
                     "team-rescue": {"respawn_health_percent": 35}, "town-pickups": {"exclusive_pickups": False},
                     "fallen-host": {"enemy_damage": .25}, "fallen-guest": {"enemy_damage": .25},
                     "split-focus": {"enemy_damage": .25}, "crowded-focus": {"enemy_damage": .25}, "squad-focus": {"enemy_damage": .25}}
            host = party.add("Host", host=True, rules=modes.get(args.scenario))
            if args.scenario == "squad-story":
                squad_story(party, host, ready)
                return
            if args.scenario == "squad":
                squad(party, host, ready)
                return
            if args.scenario == "missed-intel":
                with Link(party.port) as link:
                    missed_intel(party, host, link)
                return
            if args.scenario == "collection":
                with Link(party.port) as link:
                    collection(party, host, link)
                return
            if args.scenario in ("scenery", "compound"):
                scenery(party, host, args.scenario == "compound")
                return
            level = args.level if args.scenario in ("travel", "story", "passages", "reentry") else 3
            if args.scenario in ("street", "split-focus", "equal-range", "recycled-focus", "fallen-host", "fallen-guest", "crowded-focus", "squad-focus", "finish", "crossing", "black-ops", "regroup", "silence", "strike", "respawn", "credit", "firefight", "retarget", "enemy-loot", "host-loot", "protected-drop", "slope-drop", "contact", "body-contact", "loadouts", "squad-voices", "explosives", "blast-loss", "debris", "soldier"):
                level = 0
            elif args.scenario == "equipment-sounds":
                level = 3
            elif args.scenario in ("partner-crossings", "town", "town-pickups"):
                level = 5
            elif args.scenario in ("grenades", "gestures", "grip-loss", "tivliz-pickup"):
                level = 4
            elif args.scenario in ("pressure", "waves", "squad-fall"):
                level = 1
            host.enter(level, difficulty={"black-ops": 3, "contact": 2}.get(args.scenario, 0))
            if args.scenario in ("retarget", "split-focus", "equal-range", "recycled-focus", "fallen-host", "fallen-guest", "crowded-focus", "squad-focus", "partner-crossings", "slope-drop", "body-contact", "passages", "reentry", "town", "town-pickups", "tivliz-pickup"):
                assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
            if args.scenario in ("link", "silence", "grip-loss", "respawn", "credit", "crossing", "blast-loss", "drops", "full-drops", "busy-pool", "interrupted-drop", "enemy-loot", "host-loot", "protected-drop", "partner-crossings", "boundary-loss", "door-regroup", "squad-fall", "readmission", "seat-change"):
                with Link(party.port) as link:
                    if args.scenario == "silence":
                        link.block = "npc"
                    guest = party.add("Guest", port=link.port)
                    guest.join()
                    ready(host, guest)
                    if args.scenario == "link":
                        reconnect(host, guest, link)
                    elif args.scenario == "grip-loss":
                        grip_loss(host, guest, link)
                    elif args.scenario == "drops":
                        throwing(host, guest, link)
                    elif args.scenario == "busy-pool":
                        busy_pool(host, guest)
                    elif args.scenario == "full-drops":
                        full_drops(party, host, guest, ready)
                    elif args.scenario == "interrupted-drop":
                        interrupted_drop(host, guest, link)
                    elif args.scenario in ("enemy-loot", "host-loot", "protected-drop"):
                        shooter = host if args.scenario == "host-loot" else guest
                        enemy_loot(party, host, guest, ready, shooter, donate=args.scenario == "protected-drop")
                    elif args.scenario == "partner-crossings":
                        partner_crossings(host, guest)
                    elif args.scenario == "boundary-loss":
                        boundary_loss(host, guest, link)
                    elif args.scenario == "squad-fall":
                        squad_fall(host, guest)
                    elif args.scenario == "door-regroup":
                        door_regroup(host, guest)
                    elif args.scenario == "seat-change":
                        seat_change(party, host, guest, link, ready)
                    elif args.scenario == "readmission":
                        readmission(host, guest, link)
                    elif args.scenario == "blast-loss":
                        explosives(host, guest, link)
                    elif args.scenario == "crossing":
                        street(host, guest, False, link)
                    elif args.scenario == "silence":
                        silence(host, guest, link)
                    else:
                        delayed_death(host, guest, link, args.scenario == "respawn")
                return
            bindings = {"regroup_key": "Ctrl+K"} if args.scenario == "regroup" else None
            guest = party.add("Guest", bindings=bindings)
            guest.join()
            if args.scenario == "recovery":
                rescue(host, guest)
                outcome(host, guest)
            elif args.scenario == "shared-pickups":
                ready(host, guest)
                shared_pickups(party, host, guest, ready)
            elif args.scenario == "full-pouch":
                ready(host, guest)
                full_pouch(host, guest, 3)
            elif args.scenario == "inventory":
                ready(host, guest)
                inventory(party, host, guest, ready)
            elif args.scenario == "slope-drop":
                ready(host, guest)
                slope_drop(host, guest)
            elif args.scenario == "tivliz-pickup":
                ready(host, guest)
                tivliz_pickup(host, guest)
            elif args.scenario == "town-pickups":
                ready(host, guest)
                town_pickups(host, guest)
            elif args.scenario == "town":
                ready(host, guest)
                town(host, guest)
            elif args.scenario == "retained":
                ready(host, guest)
                retained(party, host, guest, ready)
            elif args.scenario in ("team-rescue", "door-assist", "spectator"):
                ready(host, guest)
                ally = party.add("Ally")
                ally.join()
                ready(host, ally)
                if args.scenario == "door-assist":
                    door_assist(host, guest, ally)
                elif args.scenario == "spectator":
                    spectator(host, guest, ally)
                else:
                    team_rescue(host, guest, ally)
            elif args.scenario == "continuation":
                continuation(party, host, guest)
            elif args.scenario == "retry-loss":
                with Link(party.port) as link:
                    continuation(party, host, guest, link)
            elif args.scenario == "regroup":
                ready(host, guest)
                regroup(host, guest)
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
            elif args.scenario in ("street", "finish"):
                ready(host, guest)
                street(host, guest, args.scenario == "finish")
            elif args.scenario == "black-ops":
                ready(host, guest)
                black_ops(host, guest)
            elif args.scenario == "demolition":
                ready(host, guest)
                story(host, guest, level, late_join=ready)
            elif args.scenario in ("story", "waves"):
                ready(host, guest)
                if args.scenario == "waves":
                    for client in (host, guest):
                        rules = client.probe("rules")
                        assert rules["enemy_count"] == 2 and rules["enemy_damage"] == .25, rules
                story(host, guest, level)
            elif args.scenario == "passages":
                ready(host, guest)
                passages(party, host, guest, level, ready)
            elif args.scenario == "reentry":
                ready(host, guest)
                reentry(party, host, guest, level, ready)
            elif args.scenario == "travel":
                ready(host, guest)
                travel(host, guest, level)
            elif args.scenario in ("checkpoint", "checkpoint-guest"):
                ready(host, guest)
                patient, leader = (host, guest) if args.scenario == "checkpoint" else (guest, host)
                checkpoint(patient, leader)
            elif args.scenario == "late":
                ready(host, guest)
                late(party, host, guest, ready)
            elif args.scenario == "scripts":
                ready(host, guest)
                scripts(host, guest)
            elif args.scenario == "pause":
                ready(host, guest)
                paused_shots(host, guest)
            elif args.scenario == "pause-join":
                ready(host, guest)
                paused_join(party, host, guest)
            elif args.scenario == "switch-recovery":
                ready(host, guest)
                switch_recovery(host, guest)
            elif args.scenario == "suppressors":
                ready(host, guest)
                suppressors(host, guest)
            elif args.scenario in ("voices", "squad-voices"):
                ready(host, guest)
                voices(host, guest, args.scenario == "squad-voices")
            elif args.scenario == "loadouts":
                ready(host, guest)
                loadouts(host, guest)
            elif args.scenario == "pressure":
                ready(host, guest)
                pressure(host, guest)
            elif args.scenario == "body-contact":
                ready(host, guest)
                body_contact(host, guest)
            elif args.scenario == "contact":
                ready(host, guest)
                contact(host, guest)
            elif args.scenario in ("explosives", "debris"):
                ready(host, guest)
                explosives(host, guest, debris=args.scenario == "debris")
            elif args.scenario == "equipment-sounds":
                ready(host, guest)
                equipment_sounds(host, guest)
            elif args.scenario == "recoil":
                ready(host, guest)
                recoil(host, guest)
            elif args.scenario == "gestures":
                ready(host, guest)
                gestures(host, guest)
            elif args.scenario == "soldier":
                ready(host, guest)
                soldier(host, guest)
            elif args.scenario == "firefight":
                ready(host, guest)
                firefight(host, guest)
            elif args.scenario == "equal-range":
                ready(host, guest)
                equal_range(host, guest)
            elif args.scenario in ("fallen-host", "fallen-guest"):
                ready(host, guest)
                fallen_focus(host, guest, args.scenario == "fallen-host")
            elif args.scenario == "recycled-focus":
                ready(host, guest)
                replacement(party, host, guest, ready)
            elif args.scenario == "split-focus":
                ready(host, guest)
                split_focus(host, guest)
            elif args.scenario in ("crowded-focus", "squad-focus"):
                ready(host, guest)
                players = [guest]
                count = 8 if args.scenario == "squad-focus" else 4
                for number in range(2, count):
                    player = party.add(f"Guest{number}")
                    player.join()
                    ready(host, player)
                    players.append(player)
                assert host.probe()["members"] == (1 << count) - 1
                crowded_focus(host, players)
            elif args.scenario == "retarget":
                ready(host, guest)
                retarget(host, guest)
            elif args.scenario == "strike":
                ready(host, guest)
                strikes(host, guest)
            elif args.scenario in ("launch", "grenades", "gunfire"):
                ready(host, guest)
                ally = party.add("Ally")
                ally.join()
                ready(host, ally)
                if args.scenario == "gunfire":
                    gunfire(host, guest, ally)
                    return
                ordnance(host, guest, ally, args.scenario == "grenades")


if __name__ == "__main__":
    main()
