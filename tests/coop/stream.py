"""Forward bFoundry's private loopback test stream with bounded, ordered stalls."""

import socket


def packet_id(name):
    """Match foundry::Identifier for the typed campaign frames under test."""
    value = 14695981039346656037
    for byte in ("multiplayer:" + name).encode("ascii"):
        value = ((value ^ byte) * 1099511628211) & 0xffffffffffffffff
    return value.to_bytes(8, "little")


WORLD = packet_id("world")
ITEM = packet_id("item")
VALUE = packet_id("value")
POPULATION = packet_id("population")
CONTROLS = packet_id("controls")
ARMS = packet_id("arms")

# Sizes include the reliable sequence. Projectiles and moving props carry
# additional state after the common world event.
WORLD_SIZE = {3: 138, 4: 78}
# Completion appends MissionResult after the routing and attempt fields.
# It includes one PlayerResult for each of eight players and the server route.
MISSION_COMPLETE_SIZE = 4 + 22 + 8 + 9 * 8


def observe(link, down, frame):
    """Observe the application tickets before delaying delivery to the receiver."""
    if frame[4:12] == ITEM:
        assert not down
        body = frame[4 + 10 + 13:]
        assert len(body) == 24
        ticket = int.from_bytes(body[16:20], "little")
        verb = body[21]
        if verb < 3:
            link.pickups.add((2 if verb < 2 else 3, body[22], ticket))
        else:
            assert verb in (3, 4) and not any(body[:8] + body[22:])
            category = next(kind for op, kind, number in link.pickups if number == ticket and op in (2, 3))
            link.pickups.add((6 if verb == 3 else 7, category, ticket))
        return
    if frame[4:12] != WORLD:
        return
    body = frame[4 + 10 + 13:]
    offset = 8
    for _ in range(body[4]):
        kind = body[offset + 8]
        if down and kind == 8:
            link.impacts.add(body[offset + 14:offset + 22])
        elif kind == 9:
            action = body[offset + 11]
            ticket = int.from_bytes(body[offset + 34:offset + 38], "little")
            assert down
            if action == 3:
                link.grants.add(ticket)
        if kind == 5 and body[offset + 11] == 2:
            offset += MISSION_COMPLETE_SIZE
        else:
            offset += WORLD_SIZE.get(kind, 46)
    assert offset == len(body), (body[4], offset, len(body))


class Pipe:
    """One direction of an ordered stream. Apply backpressure at 512 KiB."""

    def __init__(self, source, target, down):
        self.source = source
        self.target = target
        self.down = down
        self.buffer = bytearray()
        self.outgoing = bytearray()
        self.blocked = None

    def readable(self):
        return len(self.outgoing) < 512 * 1024

    def receive(self, link):
        data = self.source.recv(65536)
        if not data:
            raise ConnectionAbortedError
        if link.protected:
            # TLS has no visible campaign frame boundaries. Preserve the exact byte stream.
            if link.block in ("both", "down" if self.down else "up"):
                self.blocked = link.block
                link.filtered += 1
            self.outgoing.extend(data)
            return
        self.buffer.extend(data)
        while len(self.buffer) >= 4:
            length = int.from_bytes(self.buffer[:4], "little")
            assert 10 <= length <= 65535, length
            if len(self.buffer) < length + 4:
                break
            frame = bytes(self.buffer[:length + 4])
            del self.buffer[:length + 4]
            impacts = len(link.impacts)
            observe(link, self.down, frame)
            if (link.block in ("both", "down" if self.down else "up")
                    or (link.block == "impact" and len(link.impacts) > impacts)
                    or (self.down and (link.block, frame[4:12]) in (("world", WORLD), ("value", VALUE)))):
                self.blocked = link.block
                link.filtered += 1
            self.outgoing.extend(frame)

    def writable(self, block):
        if block != self.blocked:
            self.blocked = None
        return self.outgoing and not self.blocked

    def send(self):
        sent = self.target.send(self.outgoing)
        if not sent:
            raise ConnectionAbortedError
        del self.outgoing[:sent]


def accept(listener, host):
    """Connect both ends of one admitted test link, including a retry after timeout."""
    guest, _ = listener.accept()
    try:
        upstream = socket.create_connection(host, timeout=.5)
    except OSError:
        guest.close()
        return []
    for endpoint in (guest, upstream):
        endpoint.setblocking(False)
        endpoint.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    return [Pipe(guest, upstream, False), Pipe(upstream, guest, True)]
