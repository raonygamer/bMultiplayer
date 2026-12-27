"""Transfer one short UTF-8 selection between the games' private X displays."""

import contextlib
import ctypes as c
import time


REQUEST = 30  # X11 SelectionRequest and SelectionNotify.
NOTIFY = 31
HEADER = [("type", c.c_int), ("serial", c.c_ulong), ("sent", c.c_int), ("display", c.c_void_p)]
FIELDS = [(name, c.c_ulong) for name in ("requestor", "selection", "target", "property", "time")]


class Request(c.Structure):
    _fields_ = HEADER + [("owner", c.c_ulong)] + FIELDS


class Notify(c.Structure):
    _fields_ = HEADER + FIELDS


class Event(c.Union):
    _fields_ = [("request", Request), ("notify", Notify), ("pad", c.c_long * 24)]


@contextlib.contextmanager
def selection(client):
    """The game owns its display. Opening a selection on the desktop is forbidden."""
    with client.xinput() as (x, _, d):
        x.XDefaultRootWindow.restype = c.c_ulong
        x.XCreateSimpleWindow.restype = c.c_ulong
        x.XInternAtom.restype = c.c_ulong
        x.XGetSelectionOwner.restype = c.c_ulong
        root = c.c_ulong(x.XDefaultRootWindow(d))
        owner = c.c_ulong(x.XCreateSimpleWindow(d, root, 0, 0, 1, 1, 0, 0, 0))
        atoms = [c.c_ulong(x.XInternAtom(d, name, 0)) for name in (b"CLIPBOARD", b"UTF8_STRING", b"TARGETS")]
        try:
            yield x, d, owner, *atoms
        finally:
            x.XDestroyWindow(d, owner)
            x.XSync(d, 0)


def copied(client):
    """Read the actual SDL selection with a hard bound on length and wait time."""
    with selection(client) as (x, d, window, board, text, _):
        assert x.XGetSelectionOwner(d, board)
        x.XConvertSelection(d, board, text, board, window, 0)
        x.XFlush(d)
        reply = Event()
        client.wait(lambda: x.XCheckTypedEvent(d, NOTIFY, c.byref(reply)), "receive the host clipboard", 3)
        assert reply.notify.property == board.value
        actual, width = c.c_ulong(), c.c_int()
        count, rest = c.c_ulong(), c.c_ulong()
        result = c.c_void_p()
        assert not x.XGetWindowProperty(d, window, board, 0, 40, 1, text, c.byref(actual), c.byref(width),
                                        c.byref(count), c.byref(rest), c.byref(result))
        try:
            assert width.value == 8 and not rest.value and 0 < count.value <= 160
            return c.string_at(result, count.value).decode("ascii")
        finally:
            x.XFree(result)


def paste(client, value, key="Return"):
    """Serve selection requests before, during and after the key, including compositor queries."""
    assert len(value) <= 512
    with selection(client) as (x, d, window, board, text, targets):
        x.XSetSelectionOwner(d, board, window, 0)
        assert x.XGetSelectionOwner(d, board) == window.value
        message = Event()
        payload = value.encode("ascii")
        available = (c.c_ulong * 2)(targets.value, text.value)

        def serve(duration):
            end = time.monotonic() + duration
            while time.monotonic() < end:
                if not x.XCheckTypedEvent(d, REQUEST, c.byref(message)):
                    time.sleep(.005)
                    continue
                request = message.request
                target = c.c_ulong(request.requestor)
                prop = c.c_ulong(request.property or request.target)
                if request.target == targets.value:
                    x.XChangeProperty(d, target, prop, 4, 32, 0, available, 2)  # XA_ATOM
                elif request.target == text.value:
                    x.XChangeProperty(d, target, prop, text, 8, 0, payload, len(payload))
                else:
                    prop.value = 0
                reply = Event()
                reply.notify = Notify(NOTIFY, 0, 1, d, target, board, request.target, prop, request.time)
                x.XSendEvent(d, target, 0, 0, c.byref(reply))
                x.XFlush(d)

        serve(.2)
        with client.holding(key):
            serve(.14)
        serve(.72)
