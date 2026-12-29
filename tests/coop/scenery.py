"""Exercise native prop damage, streamed component lists and late-join history."""

import time


def available(client, compound):
    """Return damageable placements from the current active unit."""
    return [item for item in client.probe("props", limit=128, compound=compound)["props"]
            if (item["part"] != 255) == compound]


def states(client, item):
    """Read the entire component list because native destruction can shift its indices."""
    props = client.probe("props", target=item["id"], part=256)["props"]
    return [part["state"] for part in props]


def damage(client, item):
    """Dispatch damage to the current part through BLACK's normal damage entry."""
    result = client.probe("break", target=item["id"], part=item["part"])
    assert result.get("broken") == item["id"], (item, result)


def scenery(party, host, compound):
    """Late join after destruction, then compare local damage and server transitions."""
    host.enter(7 if compound else 3)
    count = 1 if compound else 36
    initial = available(host, compound)[:count]
    assert len(initial) == count
    for item in initial:
        damage(host, item)
    guest = party.add("Guest")
    guest.join()
    guest.logged("multiplayer: regrouped")
    for item in initial:
        target = states(host, item)
        assert item["state"] not in target
        guest.wait(lambda: states(guest, item) == target, f"restore {item['id']:x} to {target}", 8)
    print(f"Late join restored {count} damaged placements", flush=True)

    for multiple in ((True,) if compound else (False, True)):
        item = next(piece for piece in available(host, multiple) if piece["next"] > 0)
        before = states(host, item)
        assert states(guest, item) == before
        damage(guest, item)
        time.sleep(.45)
        assert states(guest, item) == states(host, item) == before
        damage(host, item)
        # Chained damage can leave dead components in the table for one tick.
        time.sleep(.3)
        expected = states(host, item)
        assert before != expected
        guest.wait(lambda: states(guest, item) == expected,
                   f"mirror {item['id']:x} to {expected}", 5)
        print(f"Rejected local damage, server changed {item['id']:x} from {before} to {expected}", flush=True)
    if compound:
        late = party.add("Late")
        late.join()
        late.wait(lambda: states(late, item) == expected, "restore the complete secondary collapse", 8)
        print("Late join also reproduced the final component table", expected, flush=True)
    for client in (host, guest):
        assert "queue rejected" not in client.lines()
