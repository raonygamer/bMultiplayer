"""Check the Veblensk objective ledger across a late join and a reconnect."""

import time


def collection(party, host, link):
    intel = (0x72AE2D2C5039ACEA, 0x72AE2D2C5039ACEC)
    host.enter(0)
    # The opening scene activates the primary objective on each copy.
    host.wait(lambda: host.probe().get("control"), "finish the opening scene")
    start = host.probe()["position"][:3]
    before = host.probe("objectives")
    assert all(item in before["items"] for item in intel)
    host.move([-180.118, -1.236, 47.132])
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
    link.block = "both"
    time.sleep(3)
    guest.move([-94.045, -.681, 10.492])
    guest.logged("collected action", 7)
    assert link.filtered and intel[1] in host.probe("objectives")["items"]
    guest.move(start)
    link.block = None
    host.logged("shared action", 7)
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
