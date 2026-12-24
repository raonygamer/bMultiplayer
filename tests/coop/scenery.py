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
    """Late join after destruction, then damage more objects from each direction."""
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

    for source, other in ((guest, host), (host, guest)):
        for multiple in ((True,) if compound else (False, True)):
            items = available(source, multiple)
            item = next(piece for piece in items if piece["next"] > 0)
            before = states(source, item)
            assert states(other, item) == before
            damage(source, item)
            # Chained damage can leave dead components in the table for one tick.
            time.sleep(.3)
            expected = states(source, item)
            assert before != expected
            other.wait(lambda: states(other, item) == expected,
                       f"mirror {item['id']:x} from {source.name} to {expected}", 5)
            print(f"{source.name} changed {item['id']:x} from {before} to {expected}", flush=True)
    for client in (host, guest):
        assert "queue rejected" not in client.lines()
