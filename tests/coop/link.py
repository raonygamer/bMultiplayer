"""Impair only the packets between two private test instances on loopback."""

import heapq
import math
import random
import select
import threading
import time

from party import room_sockets
from stream import ARMS, CONTROLS, POPULATION, accept


class Link:
    """A bounded, one-guest loopback link with jitter, loss, reordering and duplication."""

    def __init__(self, port, *, protected=False):
        self.host = ("127.0.0.1", port)
        self.protected = protected
        self.guest = None
        self.listener, self.socket = room_sockets(port)
        self.port = self.socket.getsockname()[1]
        self.listener.listen(1)
        self.done = threading.Event()
        self.thread = threading.Thread(target=self.forward)
        self.error = None
        self.block = None
        self.impacts = set()
        self.pickups = set()
        self.grants = set()
        self.dropped = self.duplicates = self.filtered = 0

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.done.set()
        self.thread.join(2)
        self.socket.close()
        self.listener.close()
        assert not self.thread.is_alive()
        if self.error:
            raise self.error

    def tickets(self, action, kind):
        """Guest item messages observed on the impaired connection, without retransmissions."""
        return {ticket for op, item, ticket in self.pickups.copy() if (op, item) == (action, kind)}

    def forward(self):
        """Interrupt datagrams independently while preserving reliable stream order."""
        pipes = []
        try:
            rng = random.Random(1771)
            pending = []
            while not self.done.is_set():
                now = time.monotonic()
                while pending and pending[0][0] <= now:
                    _, target, data = heapq.heappop(pending)
                    down = target == self.guest
                    if self.block in ("both", "down" if down else "up") or (
                            down and self.block == "npc" and data[8:16] == POPULATION) or (
                            not down and self.block == "controls" and data[8:16] == CONTROLS) or (
                            not down and self.block == "arms" and data[8:16] == ARMS):
                        self.filtered += 1
                        continue
                    self.socket.sendto(data, target)
                wait = min(.01, pending[0][0] - now) if pending else .01
                reads = [self.listener, self.socket] + [pipe.source for pipe in pipes if pipe.readable()]
                writes = [pipe.target for pipe in pipes if pipe.writable(self.block)]
                readable, writable, _ = select.select(reads, writes, [], wait)
                if self.listener in readable:
                    for pipe in pipes:
                        pipe.source.close()
                    pipes = accept(self.listener, self.host)
                    pending.clear()
                    self.guest = None
                    continue
                try:
                    for pipe in pipes:
                        if pipe.source in readable:
                            pipe.receive(self)
                        if pipe.target in writable and pipe.writable(self.block):
                            pipe.send()
                except BlockingIOError:
                    pass
                except ConnectionError:
                    for pipe in pipes:
                        pipe.source.close()
                    pipes.clear()
                if self.socket not in readable:
                    continue
                data, address = self.socket.recvfrom(65535 if self.protected else 2048)
                if address[0] != "127.0.0.1" or (not self.protected and len(data) < 18):
                    continue
                if self.guest is None and address != self.host:
                    self.guest = address
                if address not in (self.host, self.guest) or not self.guest:
                    continue
                # DTLS records are opaque. Apply the same loss to the handshake as to play.
                control = not self.protected and data[:8] == bytes(8)
                if len(pending) >= 512 or (not control and rng.random() < .09):
                    self.dropped += 1
                    continue
                target = self.host if address == self.guest else self.guest
                now = time.monotonic()
                heapq.heappush(pending, (now + rng.uniform(.012, .079), target, data))
                if not control and rng.random() < .07:
                    self.duplicates += 1
                    heapq.heappush(pending, (now + rng.uniform(.012, .1), target, data))
        except Exception as error:
            self.error = error
        finally:
            for pipe in pipes:
                pipe.source.close()


def body(client, slot):
    actors = client.probe("actors").get("actors", ())
    return sum(actor["partner"] == slot for actor in actors)


def burst(shooter, receiver):
    """Every shot is heard once, including after the per-peer sequence resets."""
    before = receiver.probe("gunfire")
    rounds = shooter.probe()["rounds"]
    shooter.key("Mouse1", .48)
    count = rounds - shooter.probe()["rounds"]
    assert 0 < count < 20, (rounds, count)
    receiver.wait(lambda: receiver.probe("gunfire")["sounds"] >= before["sounds"] + count, "receive a complete burst", 6)
    time.sleep(.6)
    after = receiver.probe("gunfire")
    for name in ("sounds", "flashes"):
        assert after[name] - before[name] == count, (name, count, before, after)


def replace_host(party, host, guest):
    """A fresh server at the same endpoint can have the same level, unit and load number."""
    guest.probe("down")
    guest.wait(lambda: guest.probe()["spectating"] == 0, "spectate before the server leaves", 10)
    previous = guest.probe()
    loads = guest.lines().count("multiplayer: joining level ")
    moves = guest.lines().count("multiplayer: regrouped ")
    host.probe("stop")
    host.close()
    guest.wait(lambda: guest.probe().get("failed"), "leave spectator mode after the host exits", 12)
    replacement = party.add("Return", host=True)
    replacement.enter(previous["level"], previous["unit"])
    guest.wait(lambda: guest.lines().count("multiplayer: joining level ") > loads, "enter the replacement session", 20)
    guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") > moves, "land beside the replacement host", 45)
    for client, slot in ((guest, 0), (replacement, 1)):
        client.wait(lambda: client.probe().get("control") and body(client, slot) == 1, "recover one living teammate", 25)
        current = client.probe()
        assert current["members"] == 3 and current["state"] == 0 and current["health"] > 0
        assert not current["failed"] and not current["ending"]
    assert guest.lines().count("multiplayer: joining level ") == loads + 1
    print("Recovered a fallen guest under a new host at the same address and mission", flush=True)


def silence(host, guest, link):
    """Keep the host in charge through a pause, loss of AI updates and loss of all downstream packets."""
    def population(client):
        return {a["key"]: a for a in client.probe("actors")["actors"]
                if a["partner"] == 15 and not a["state"] and a["health"] > 0 and a["key"]}

    def held(label):
        time.sleep(.7)
        start = population(guest)
        assert start
        for _ in range(12):
            time.sleep(.21)
            observed = population(guest)
            common = start.keys() & observed.keys()
            assert common, label
            for key in common:
                a = observed[key]
                assert a["kinematic"] and not a["fire"] and not a["melee"] and not a["rate"], (label, a)
                assert math.dist(a["position"][:3], start[key]["position"][:3]) < .12, (label, a, start[key])
        assert guest.probe()["members"] == 3
        print(f"{label} held {len(common)} controllers without new attacks", flush=True)

    def match():
        source = population(host)
        replica = population(guest)
        if not source or source.keys() != replica.keys():
            return False
        for key, actor in source.items():
            if math.dist(actor["position"][:3], replica[key]["position"][:3]) > .15:
                return False
        return len(source)

    def pause():
        host.key("Escape")
        host.wait(lambda: host.probe()["paused"], "pause source", 5)

    def resume():
        host.key("Escape")
        host.wait(lambda: host.probe()["control"], "resume source", 6)

    loads = guest.lines().count("multiplayer: joining level ")
    host.wait(lambda: any(a["fire"] or a["rate"] for a in population(host).values()), "start firefight", 15)
    assert link.block == "npc" and link.filtered
    held("Admission without actor packets")
    pause()
    guest.wait(lambda: guest.probe()["paused"], "stop the guest's AI tick before the first snapshot", 6)
    guest.key("Escape")
    guest.wait(lambda: guest.call("pages").get("current") == "PauseMenu", "open the guest menu", 6)
    before = population(guest)
    frozen = guest.probe()["world_time"]
    link.block = None
    guest.wait(match, "catch the first actor snapshot", 7)
    added = population(guest).keys() - before.keys()
    assert added, "expected the host's patrol to arrive while the guest was paused"
    held("Host pause")
    assert guest.probe()["world_time"] == frozen
    assert guest.call("pages").get("current") == "PauseMenu"
    guest.key("Escape")
    guest.wait(lambda: guest.call("pages").get("current") != "PauseMenu", "dismiss only the guest menu", 6)
    assert guest.probe()["paused"]
    print(f"Guest took control of {len(added)} new replicas while paused", flush=True)
    resume()
    for direction in ("npc", "down"):
        time.sleep(.8)
        before = link.filtered
        link.block = direction
        held(direction)
        assert link.filtered > before
        pause()
        link.block = None
        count = guest.wait(match, "match the paused host by script identity and position", 7)
        print(f"Recovered {count} matching actors after {direction}", flush=True)
        resume()
    assert guest.lines().count("multiplayer: joining level ") == loads


def reconnect(host, guest, link):
    """Recover from either direction timing out. Keep the existing local mission."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    for c, slot in ((host, 1), (guest, 0)):
        c.wait(lambda: body(c, slot) == 1, "create a partner")
    burst(guest, host)
    burst(host, guest)
    loads = guest.lines().count("multiplayer: joining level ")
    for direction in ("down", "up"):
        saves = guest.lines().count("multiplayer: restored ")
        moves = guest.lines().count("multiplayer: regrouped ")
        health = guest.probe()["health"]
        link.block = direction
        receiver = guest if direction == "down" else host
        if direction == "down":
            guest.wait(lambda: not body(guest, 0), "retire the stale host projection", 6)
            guest.probe("complete")
            time.sleep(.4)
            assert not guest.probe()["ending"], "a missing pose must not transfer mission authority"
        else:
            # Blocking a player's uplink must not remove that player from
            # the world while the connection is still admitted.
            host.wait(lambda: host.probe("locomotion", slot=1).get("age", 0) >= 2000,
                      "expire stale controls", 6)
            frozen = host.probe("locomotion", slot=1)
            assert frozen["speed"] == 0 and frozen["placement"]
            guest.key("w", .7)
            after = host.probe("locomotion", slot=1)
            assert after["placement"] == frozen["placement"] and after["speed"] == 0
            assert math.dist(after["position"], frozen["position"]) < .1
            bodies = [a for a in host.probe("actors")["actors"] if a["partner"] == 1]
            assert len(bodies) == 1 and "assembly" in bodies[0] and not bodies[0]["kinematic"]
            key = bodies[0]["key"]
            assert host.probe("shock", target=key)["queued"] == 0, "friendly fire is disabled"
            assert host.probe("shock", target=key, hostile=True)["queued"] == 125
            health -= 100
            guest.wait(lambda: guest.probe()["health"] == health, "take server blast damage while silent", 4)
        receiver.wait(lambda: receiver.probe()["members"] in (0, 1), "expire the silent peer", 18)
        link.block = None
        restored = time.monotonic()
        for c, slot in ((host, 1), (guest, 0)):
            c.wait(lambda: c.probe()["members"] == 3 and body(c, slot) == 1, "restore one partner", 24)
        guest.wait(lambda: guest.lines().count("multiplayer: restored ") > saves, "resynchronize objectives", 12)
        guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") > moves, "regroup after reconnect", 12)
        assert guest.probe()["slot"] == 1
        assert guest.lines().count("multiplayer: joining level ") == loads
        elapsed = time.monotonic() - restored
        time.sleep(1)
        assert guest.probe()["health"] == health, "a reconnect changed the guest's health"
        burst(guest, host)
        print(f"Rejoined {elapsed:.2f}s after {direction} resumed with one body and exact shot counts", flush=True)

    # Losing the camera feed does not mean the host has died. Do not
    # reload the guest's level or hand out a free revive on reconnection.
    guest.probe("down")
    guest.wait(lambda: guest.probe()["spectating"] == 0, "spectate the host", 8)
    restored = guest.lines().count("local ammo rules restored")
    link.block = "down"
    guest.wait(lambda: not body(guest, 0), "expire the spectator's target", 6)
    time.sleep(1.5)
    held = guest.probe()
    assert host.probe()["control"] and held["members"] == 3
    assert not held.get("failed") and held["state"] in (2, 3), held
    assert guest.lines().count("local ammo rules restored") == restored
    link.block = None
    guest.wait(lambda: guest.probe()["spectating"] == 0 and body(guest, 0) == 1, "resume spectator feed", 8)
    host.key("f", 3.3)
    guest.wait(lambda: guest.probe().get("control"), "revive after spectator interruption", 6)
    assert guest.lines().count("multiplayer: joining level ") == loads
    print("Reacquired the same host camera and revived without a reload", flush=True)

    dropped = link.filtered
    link.block = "world"
    host.probe("victory")
    guest.wait(lambda: link.filtered > dropped, "hold the ordered victory report", 5)
    link.block = None
    stats = host.probe("objectives")["counts"]
    assert stats[0] == 1
    guest.wait(lambda: guest.probe("objectives").get("counts") == stats, "restore the retained report", 9)
    guest.wait(lambda: guest.probe().get("ending"), "enter the result sequence", 9)
    assert link.dropped and link.duplicates and link.filtered > dropped
    print(f"Received the final report with {link.dropped} random losses and {link.duplicates} duplicate packets", flush=True)
