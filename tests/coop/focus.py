"""Transfer focus only between windows on one test instance's private X server."""

from contextlib import contextmanager
import ctypes
import json
import time

from link import body


@contextmanager
def unfocused(client):
    assert client.display.startswith(":") and client.display != ":0"
    assert client.env["XDG_RUNTIME_DIR"] == client.runtime.name
    lib = ctypes.CDLL("libX11.so.6")
    lib.XOpenDisplay.restype = ctypes.c_void_p
    lib.XDefaultRootWindow.restype = lib.XCreateSimpleWindow.restype = ctypes.c_ulong
    display = ctypes.c_void_p(lib.XOpenDisplay(client.display.encode()))
    assert display.value

    def current():
        window, revert = ctypes.c_ulong(), ctypes.c_int()
        lib.XGetInputFocus(display, ctypes.byref(window), ctypes.byref(revert))
        return window

    # Xlib's default error handler exits the interpreter before the child
    # groups can be reaped. Keep failures local to this private display.
    errors = []
    callback = ctypes.CFUNCTYPE(ctypes.c_int, ctypes.c_void_p, ctypes.c_void_p)

    @callback
    def on_error(_, event):
        errors.append(bool(event))
        return 0

    lib.XSetErrorHandler.restype = ctypes.c_void_p
    previous = lib.XSetErrorHandler(on_error)
    game = current()
    root = ctypes.c_ulong(lib.XDefaultRootWindow(display))
    temporary = ctypes.c_ulong(lib.XCreateSimpleWindow(display, root, 0, 0, 800, 600, 0, 0, 0))
    try:
        assert game.value > 1
        lib.XStoreName(display, temporary, b"Focus test")
        changes = 1 << 17
        lib.XSelectInput(display, temporary, changes)
        lib.XMapRaised(display, temporary)
        lib.XSync(display, 0)
        event = (ctypes.c_long * 24)()
        end = time.monotonic() + 3
        while time.monotonic() < end:
            if lib.XCheckWindowEvent(display, temporary, changes, event) and event[0] == 19:
                break
            time.sleep(.02)
        else:
            raise TimeoutError("Private focus window never became visible")
        lib.XSetInputFocus(display, temporary, 2, 0)
        lib.XSync(display, 0)
        assert not errors and current().value == temporary.value
        yield
        assert current().value == temporary.value
    finally:
        lib.XSetInputFocus(display, game, 2, 0)
        lib.XDestroyWindow(display, temporary)
        lib.XCloseDisplay(display)
        lib.XSetErrorHandler(ctypes.c_void_p(previous))
    assert not errors


def focus(host, guest):
    """Outlast stale samples on each window and confirm offline focus loss still pauses."""
    paused = "presentation: paused while unfocused"
    resumed = "presentation: running while unfocused"
    for client, observer, slot in ((host, guest, 0), (guest, host, 1)):
        client.wait(lambda: body(observer, slot) == 1, "receive the partner before switching windows")
        prior = client.lines().count(paused)
        with unfocused(client):
            time.sleep(3.25)
            assert client.lines().count(paused) == prior
            assert body(observer, slot) == 1 and observer.probe()["members"] == 3
        client.wait(lambda: client.probe().get("control"), "refocus the mission", 5)
    host.probe("stop")
    host.wait(lambda: host.probe()["members"] == 0, "leave the session")
    before = host.lines()
    with unfocused(host):
        host.wait(lambda: host.lines().count(paused) > before.count(paused), "restore offline pause", 4)
    host.wait(lambda: host.lines().count(resumed) > before.count(resumed), "resume offline", 4)
    for client in (host, guest):
        settings = client.root / "mods/data/bfoundry/settings.json"
        assert json.loads(settings.read_text())["interface"]["pause_unfocused"]
    print("Both peers kept ticking without focus and offline pause was restored", flush=True)
