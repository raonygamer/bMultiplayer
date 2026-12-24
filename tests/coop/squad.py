"""Check a full campaign room, including a player waiting for a free seat."""

import itertools
import math


def confirmed(client, members):
    state = client.probe()
    if state["members"] != sum(1 << slot for slot in members) or state["slot"] not in members:
        return False
    visible = [a["partner"] for a in client.probe("actors").get("actors", ()) if a["partner"] != 15]
    expected = members - {state["slot"]}
    return sorted(visible) == sorted(expected)


def formation(clients):
    for client in clients:
        client.wait(lambda: client.probe().get("control"), "take control")
        if client != clients[0]:
            client.logged("multiplayer: regrouped", 15)
    for client in clients:
        client.wait(lambda: confirmed(client, set(range(8))), "see seven distinct partners", 12)
    positions = [client.probe()["position"][:3] for client in clients]
    closest = min(math.dist(a, b) for a, b in itertools.combinations(positions, 2))
    assert closest >= .75, positions
    print(f"All eight copies agree on the squad, nearest pair {closest:.2f} m apart", flush=True)


def squad(party, host):
    """Load guests one by one, then release slot 3 and admit the next player."""
    host.enter(3)
    clients = [host]
    for slot in range(1, 8):
        guest = party.add(f"Guest{slot}")
        clients.append(guest)
        guest.join()
        assert guest.probe()["slot"] == slot
    formation(clients)
    waiting = party.add("Reserve")
    waiting.boot()
    waiting.logged("members 0x00 full true", 8)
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
