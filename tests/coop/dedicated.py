"""Exercise a server without a local player, debug mission launch or menu input."""

import time

from link import body
from travel import activate, enter, settled, wait_at_door


def dedicated(party):
    """Start on the first guest, run one- and two-person replication and recover a wipe."""
    server = party.add("Server", host=True, rules={"role": "dedicated", "level": 3, "difficulty": 1})
    server.logged("multiplayer: dedicated 127.")
    waiting = server.probe("lobby")
    assert waiting["slot"] == 15 and not waiting["members"] and not waiting["callsigns"], waiting
    assert not server.call("mission").get("mission")
    first = party.add("One")
    server.logged("multiplayer: dedicated mission 3 difficulty 1", 40)
    first.join()
    first.wait(lambda: first.probe().get("control"), "enter the unattended campaign", 30)
    server.wait(lambda: body(server, 1) == 1, "create the first remote on the server", 10)
    for client in (server, first):
        state = client.probe()
        assert state["dedicated"] and state["members"] == 2 and state["level"] == 3
        assert [peer["slot"] for peer in state["players"]] == [1], state
        assert client.call("mission")["difficulty"] == 1
        assert body(client, 0) == 0
    print("One human joined an unattended server with no player zero", flush=True)
    second = party.add("Two")
    second.join()
    second.wait(lambda: second.probe().get("control"), "join the active campaign", 30)
    for client, slots in ((server, (1, 2)), (first, (2,)), (second, (1,))):
        client.wait(lambda: client.probe()["members"] == 6 and
                    all(body(client, slot) == 1 for slot in slots), "replicate the two human players", 12)
        assert body(client, 0) == 0
        assert [p["slot"] for p in client.probe()["players"]] == [1, 2]
    time.sleep(2.2)
    before = second.probe("gunfire")
    magazine = first.probe()["rounds"]
    first.key("Mouse1", .48)
    shots = magazine - first.probe()["rounds"]
    assert shots > 0
    second.wait(lambda: second.probe("gunfire")["sounds"] == before["sounds"] + shots, "hear the first guest", 6)
    print(f"Server replicated two players and relayed {shots} accepted shots", flush=True)
    activate(second, first, 1)
    wait_at_door(second, first, 1)
    assert server.probe()["unit"] == 1
    enter(first, 2, 2)
    for client in (server, first, second):
        client.wait(lambda: settled(client, 2), "advance only when both humans reach the gate", 25)
        assert body(client, 0) == 0
    print("Dedicated campaign held the first guest and advanced both together to unit 2", flush=True)
    first.probe("down")
    time.sleep(.5)
    assert not server.probe().get("failed")
    second.probe("down")
    server.wait(lambda: server.lines().count("multiplayer: dedicated mission") == 2, "restart after a squad wipe", 15)
    for client in (first, second):
        client.wait(lambda: client.lines().count("multiplayer: restored ") == 2 and client.probe().get("control"),
                    "join the new load exactly once", 60)
    print("Both players followed one automatic squad retry", flush=True)
