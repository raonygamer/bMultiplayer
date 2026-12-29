"""Check the Veblensk objective ledger across a late join and a reconnect."""

import math
import time


def interrupt(host, guest, link):
    """Stop input until it expires while the server retains the guest's body."""
    slot = guest.probe("lobby")["slot"]
    host.wait(lambda: host.probe("locomotion", slot=slot).get("playing"), "activate the guest", 5)
    link.block = "both"

    def stopped():
        sample = host.probe("locomotion", slot=slot)
        return sample.get("age", 0) > 2200 and sample.get("speed") == 0 and sample["position"]

    return slot, host.wait(stopped, "retain a stationary guest after input expires", 6)


def collection(party, host, link):
    intel = (0x72AE2D2C5039ACEA, 0x72AE2D2C5039ACEC)
    host.enter(0)
    # The opening scene activates the primary objective on each copy.
    host.wait(lambda: host.probe().get("control"), "finish the opening scene")
    start = host.probe()["position"][:3]
    before = host.probe("objectives")
    assert all(item in before["items"] for item in intel)
    points = {item["key"]: item["position"][:3] for item in before["collectibles"]}
    host.move(points[intel[0]])
    host.logged("collected action", 7)
    host.move(start)
    first = host.probe("objectives")
    assert first["counts"][4] == 1 and first["rows"] != before["rows"]
    guest = party.add("Guest", port=link.port)
    guest.join()
    guest.logged("multiplayer: regrouped")
    guest.wait(lambda: intel[0] not in guest.probe("objectives")["items"], "hide the collected item", 8)
    joined = guest.probe("objectives")
    assert joined["rows"] == host.probe("objectives")["rows"] and joined["counts"][4] == 1
    assert intel[1] in joined["items"]
    slot, origin = interrupt(host, guest, link)
    # Client.move requests a server placement. Only the disconnected copy
    # should visit this item, so move its local character directly.
    point = points[intel[1]]
    assert guest.call("player", action="move", position=point, heading=0.)["ok"]
    guest.wait(lambda: math.dist(guest.probe()["position"][:3], point) < 1.25,
               "overlap the intel on the isolated guest", 3)
    time.sleep(.5)
    assert math.dist(host.probe("locomotion", slot=slot)["position"], origin) < .1
    for client in (guest, host):
        isolated = client.probe("objectives")
        assert isolated["counts"][4] == 1 and intel[1] in isolated["items"], isolated
    assert link.filtered
    link.block = None
    host.wait(lambda: host.probe("locomotion", slot=slot).get("age", 1000) < 150, "resume guest input", 6)
    guest.wait(lambda: math.dist(guest.probe()["position"][:3], origin) < .5,
               "correct the isolated walk to the server position", 6)
    assert host.probe("objectives")["counts"][4] == 1, "disconnected walk awarded intel"
    guest.move(points[intel[1]])
    guest.logged("shared action", 7)
    guest.move(start)
    host.wait(lambda: intel[1] not in host.probe("objectives")["items"], "share the new pickup", 8)
    time.sleep(.5)
    shared = host.probe("objectives")
    assert shared["rows"] == guest.probe("objectives")["rows"]
    assert shared["counts"][4] == guest.probe("objectives")["counts"][4] == 2
    guest.close()
    host.wait(lambda: host.probe()["members"] == 1, "release the previous slot", 20)
    replacement = party.add("Replacement")
    replacement.join()
    replacement.logged("multiplayer: regrouped")
    state = replacement.probe("objectives")
    assert state["slot"] == 1 and state["counts"][4] == 2 and state["rows"] == host.probe("objectives")["rows"]
    assert not set(intel).intersection(state["items"])
    print("Late join, interrupted pickup and slot reuse retained both objectives exactly once", flush=True)


def missed_intel(party, host, link):
    """The host collects both entries while the recipient cannot receive updates."""
    host.enter(0)
    host.wait(lambda: host.probe().get("control"), "finish the opening scene")
    start = host.probe()["position"][:3]
    guest = party.add("Guest", port=link.port)
    guest.join()
    guest.logged("multiplayer: regrouped")
    assert guest.probe("objectives")["counts"][4] == 0
    baseline = guest.lines().count("multiplayer: restored ")
    interrupt(host, guest, link)
    for count, point in enumerate(([-180.118, -1.236, 47.132], [-94.045, -.681, 10.492]), 1):
        host.move(point)
        host.wait(lambda: host.probe("objectives")["counts"][4] == count, "advance the host objective", 3)
    host.move(start)
    assert guest.probe("objectives")["counts"][4] == 0 and link.filtered
    link.block = None
    guest.wait(lambda: guest.probe("objectives")["counts"][4] == 2, "receive missed objectives", 8)
    time.sleep(.5)
    assert guest.probe("objectives")["rows"] == host.probe("objectives")["rows"]
    assert guest.lines().count("multiplayer: restored ") == baseline
    assert guest.lines().count("multiplayer: shared action ") == 2
    print("Two server pickups reached the returning guest once each without a second baseline", flush=True)
