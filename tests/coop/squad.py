"""Check a full campaign room, including a player waiting for a free seat."""

import itertools
import math

from combat import enemies
from travel import scripts


def confirmed(client, members):
    state = client.probe()
    if state["members"] != sum(1 << slot for slot in members) or state["slot"] not in members:
        return False
    pool = client.probe("actors")
    actors = pool.get("actors", ())
    team = [a for a in actors if a["partner"] != 15]
    expected = members - {state["slot"]}
    if sorted(a["partner"] for a in team) != sorted(expected):
        return False
    count = 16 + len(expected)
    return (pool["count"] == count and pool["capacity"] == pool["behaviours"] == 23 and not pool["free"]
            and len({a["assembly"] for a in actors if "assembly" in a}) == count
            and len({a["slot"] for a in team if 16 <= a["slot"] < 23}) == len(expected)
            and pool["inline"] == 17 and pool["fixtures"] <= pool["limit"])


def formation(clients):
    for client in clients:
        client.wait(lambda: client.probe().get("control"), "take control")
        if client != clients[0]:
            client.logged("multiplayer: regrouped", 15)
    for client in clients:
        client.wait(lambda: confirmed(client, set(range(8))), "see seven partners and sixteen enemies with active physics", 12)
    keys = enemies(clients[0]).keys()
    assert len(keys) == 16
    for client in clients[1:]:
        client.wait(lambda: enemies(client).keys() == keys, "match sixteen mission enemies by script identity", 8)
    positions = [client.probe()["position"][:3] for client in clients]
    closest = min(math.dist(a, b) for a, b in itertools.combinations(positions, 2))
    assert closest >= .75, positions
    print(f"All eight copies agree on the squad, nearest pair {closest:.2f} m apart", flush=True)


def squad(party, host, ready):
    """Load guests one by one, then release slot 3 and admit the next player."""
    host.enter(3)
    clients = [host]
    for slot in range(1, 8):
        guest = party.add(f"Guest{slot}")
        clients.append(guest)
        guest.join()
        assert guest.probe()["slot"] == slot
        if slot == 1:
            ready(host, guest)
            scripts(host, guest)
            # Stay near the launch point after both scripts have filled the mission roster.
            host.move([200.82, 18.75, -8.43])
            guest.move([201, 18.75, -7.2])
    formation(clients)
    waiting = party.add("Reserve")
    waiting.boot()
    waiting.logged("members 0x00 admission SERVER FULL", 8)
    assert waiting.probe()["members"] == 0
    assert host.probe()["members"] == 255
    clients[3].close()
    waiting.join()
    assert waiting.probe()["slot"] == 3
    clients[3] = waiting
    formation(clients)
    waiting.close()
    for client in party.clients:
        client.wait(lambda: confirmed(client, set(range(8)) - {3}), "remove the departing player", 22)
    print("Waiting player reused slot 3 without displacing any other player", flush=True)
