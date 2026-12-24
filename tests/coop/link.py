"""Impair only the packets between two private test instances on loopback."""

import heapq
import random
import select
import socket
import threading
import time


class Link:
    """A bounded, one-guest loopback link with jitter, loss, reordering and duplication."""

    def __init__(self, port):
        self.host = ("127.0.0.1", port)
        self.guest = None
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind(("127.0.0.1", 0))
        self.port = self.socket.getsockname()[1]
        self.done = threading.Event()
        self.thread = threading.Thread(target=self.forward)
        self.error = None
        self.block = None
        self.dropped = self.duplicates = self.filtered = 0

    def __enter__(self):
        self.thread.start()
        return self

    def __exit__(self, *_):
        self.done.set()
        self.thread.join(2)
        self.socket.close()
        assert not self.thread.is_alive()
        if self.error:
            raise self.error

    def forward(self):
        try:
            rng = random.Random(1771)
            pending = []
            while not self.done.is_set():
                now = time.monotonic()
                while pending and pending[0][0] <= now:
                    _, target, data = heapq.heappop(pending)
                    # BKCO v19's kind is byte 6. Drop all reliable world records
                    # in the last test to force a retained completion report.
                    if target == self.guest and (self.block == "down" or (self.block == "world" and data[6] == 6)):
                        self.filtered += 1
                        continue
                    if target == self.host and self.block == "up":
                        self.filtered += 1
                        continue
                    self.socket.sendto(data, target)
                wait = min(.025, pending[0][0] - now) if pending else .025
                if not select.select([self.socket], [], [], wait)[0]:
                    continue
                data, address = self.socket.recvfrom(2048)
                if address[0] != "127.0.0.1" or len(data) < 20 or data[:4] != b"BKCO":
                    continue
                if self.guest is None and address != self.host:
                    self.guest = address
                if address not in (self.host, self.guest) or not self.guest:
                    continue
                if rng.random() < .09 or len(pending) >= 512:
                    self.dropped += 1
                    continue
                target = self.host if address == self.guest else self.guest
                now = time.monotonic()
                heapq.heappush(pending, (now + rng.uniform(.012, .079), target, data))
                if rng.random() < .07:
                    self.duplicates += 1
                    heapq.heappush(pending, (now + rng.uniform(.012, .1), target, data))
        except Exception as error:
            self.error = error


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


def reconnect(host, guest, link):
    """Recover from either direction timing out. Keep the existing local mission."""
    assert host.call("enemy", action="freeze_all", enabled=True)["ok"]
    for c, slot in ((host, 1), (guest, 0)):
        c.wait(lambda: body(c, slot) == 1, "create a partner")
    burst(guest, host)
    burst(host, guest)
    for direction in ("down", "up"):
        saves = guest.lines().count("multiplayer: restored ")
        moves = guest.lines().count("multiplayer: regrouped ")
        link.block = direction
        receiver, slot = (guest, 0) if direction == "down" else (host, 1)
        receiver.wait(lambda: not body(receiver, slot), "retire the stale body", 6)
        receiver.wait(lambda: receiver.probe()["members"] in (0, 1), "expire the silent peer", 18)
        link.block = None
        for c, slot in ((host, 1), (guest, 0)):
            c.wait(lambda: c.probe()["members"] == 3 and body(c, slot) == 1, "restore one partner", 24)
        guest.wait(lambda: guest.lines().count("multiplayer: restored ") > saves, "resynchronize objectives", 12)
        guest.wait(lambda: guest.lines().count("multiplayer: regrouped ") > moves, "regroup after reconnect", 12)
        assert guest.probe()["slot"] == 1
        time.sleep(1)
        burst(guest, host)
        print(f"Rejoined after {direction} timeout with one body and exact shot counts", flush=True)

    dropped = link.filtered
    link.block = "world"
    host.probe("victory")
    stats = host.probe("objectives")["counts"]
    assert stats[0] == 1
    guest.wait(lambda: guest.probe("objectives").get("counts") == stats, "restore the retained report", 9)
    guest.wait(lambda: guest.probe().get("ending"), "enter the result sequence", 9)
    assert link.dropped and link.duplicates and link.filtered > dropped
    print(f"Received the final report with {link.dropped} random losses and {link.duplicates} duplicate packets", flush=True)
