"""Verify saved ranks and personal kills in the retail Operator Profile."""

from concurrent.futures import ThreadPoolExecutor
import time

from combat import delayed_death
from link import Link
from lobby import host_room, join_by_port, press
from progression import page, street
from story import select_mission, start_easy, story


def completion(snapshot):
    """BLACK counts unlocked missions past Attempted, weighted by difficulty."""
    weights = [value for tier in snapshot["weights"] for value in tier]
    assert len(weights) == 32 and sum(weights) == 100
    return sum(weight for weight, result, unlocked in zip(
        weights, snapshot["results"], snapshot["unlocked"], strict=True) if result > 0 and unlocked)


def profile(party, source):
    """Restart with a private copy of a real save and read the formatted report."""
    party.profiles = source.root / "storage"
    client = party.add(source.name, lobby=True)
    client.boot()
    assert page(client).lower() == "blacktitlemenu"
    time.sleep(2)
    press(client, "Down", "Down", "Down", "Return")
    client.wait(lambda: page(client) == "OperatorProfile", "inspect the saved rank", 8)
    snapshot = client.probe("career")
    client.close()
    values = snapshot["statistics"]
    assert values["rank"] and values["completion"] == f"{completion(snapshot)}%", values
    print(f"{source.name} reopened at {values['completion']} with rank {values['rank']}", flush=True)
    return snapshot


def career(party, ready, full):
    """Join a returning host with a fresh operator, then read both profiles after restart."""
    host = party.add("Host", host=True, lobby=True)
    party.profiles = party.root / "blank"
    party.profiles.mkdir()
    guest = party.add("Guest", lobby=True)
    with ThreadPoolExecutor(max_workers=2) as workers:
        jobs = [workers.submit(player.boot, 230) for player in (host, guest)]
        for job in jobs:
            job.result()
    assert page(host).lower() == "blacktitlemenu" and page(guest).lower() == "blacktitlemenu2"
    original = host.probe("career")
    assert completion(guest.probe("career")) == 0
    with Link(party.port) as link:
        host_room(host, party.port)
        join_by_port(guest, link.port)
        press(host, "Return")
        for index, level in enumerate((0, 1, 5, 3, 4, 6, 7, 8) if full else (0,)):
            select_mission(host, index)
            loads = start_easy(host, guest, level, ready)
            if not index:
                delayed_death(host, guest, link, False)
                street(host, guest, False, link)
            else:
                story(host, guest, level)
            assert guest.lines().count("multiplayer: restored ") == loads
            progress = guest.probe("career")
            expected = sum(progress["weights"][0][:index + 1])
            assert completion(progress) == expected, (level, progress)
            assert all(result == 2 for result in progress["results"][:index + 1]), progress
            if index < 7:
                assert progress["unlocked"][index + 1], progress
            print(f"Mission {index + 1} saved at {expected}% on a new operator", flush=True)
        assert link.dropped and link.duplicates and link.filtered
        existing = host.probe("career")
        assert all(new >= old for old, new in zip(original["results"], existing["results"], strict=True))
        for player in (guest, host):
            player.close()
    for player, previous in ((guest, progress), (host, existing)):
        restored = profile(party, player)
        for key in ("results", "unlocked"):
            assert restored[key] == previous[key], (player.name, key, restored[key], previous[key])
        if player is guest and not full:
            values = restored["statistics"]
            assert (values["enemies"], values["headshots"]) == ("1", "0"), values
            print("The delayed kill appeared exactly once in the new operator's career", flush=True)
