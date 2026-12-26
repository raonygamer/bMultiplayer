"""Independent bRunner clients for live campaign tests on a Linux development build."""

import contextlib
import ctypes
import json
import os
from pathlib import Path
import runpy
import secrets
import shutil
import signal
import socket
import subprocess
import sys
import tempfile
import time


def free_port(kind):
    """Select an unused loopback port, keeping unrelated instances out of the test."""
    with socket.socket(socket.AF_INET, kind) as handle:
        handle.bind(("127.0.0.1", 0))
        return handle.getsockname()[1]


def launch():
    """Tell the test which *private* display was created, then become the game."""
    display = os.environ["DISPLAY"]
    if not display.startswith(":") or display == ":0":
        raise RuntimeError("Expected a private gamescope Xwayland display")
    keys = ("DISPLAY", "XAUTHORITY", "WAYLAND_DISPLAY", "GAMESCOPE_WAYLAND_DISPLAY")
    data = {key: os.environ[key] for key in keys if key in os.environ}
    Path("window.json").write_text(json.dumps([os.getpid(), data]))
    os.execv(sys.argv[1], sys.argv[1:])


class Party:
    """One host and independently controlled guests, each with its own copy of a test profile."""

    def __init__(self, root, runner, mods, disc, profiles, gameplay=True, guest_fps=30, release=False):
        self.root = root
        self.runner = runner
        self.mods = mods
        self.disc = disc
        self.profiles = profiles
        self.gameplay = gameplay
        self.guest_fps = guest_fps
        self.release = release
        self.extras = tuple(name for name in ("baudio", "bgraphics") if release and (mods / name / "mod.json").is_file())
        self.clients = []
        self.request = runpy.run_path(str(runner / "packages/bFoundry/tools/debug-client.py"))["request"]
        self.port = free_port(socket.SOCK_DGRAM)

    def __enter__(self):
        self.token = os.environ.get("BRUNNER_DEBUG_TOKEN")
        os.environ["BRUNNER_DEBUG_TOKEN"] = secrets.token_hex(32)
        return self

    def __exit__(self, *_):
        try:
            for client in reversed(self.clients.copy()):
                client.close()
        finally:
            if self.token is None:
                os.environ.pop("BRUNNER_DEBUG_TOKEN", None)
            else:
                os.environ["BRUNNER_DEBUG_TOKEN"] = self.token

    def add(self, name, host=False, lobby=False, port=None, settings=None, disc=None, bindings=None, rules=None):
        client = Client(self, name)
        self.clients.append(client)
        client.start(host, lobby, self.port if port is None else port, settings, disc or self.disc, bindings, rules)
        return client


class Client:
    """Wrap the native debugger and XTest input, including the child process group."""

    def __init__(self, party, name):
        self.party = party
        self.name = name
        self.root = Path(tempfile.mkdtemp(prefix="peer-", dir=party.root))
        self.port = free_port(socket.SOCK_STREAM)
        self.server = None
        self.pid = None
        self.runtime = None
        self.display = None
        self.log = self.root / "runner.log"

    def prepare(self, host, lobby, port, bindings, rules=None):
        mods = self.root / "mods"
        mods.mkdir()
        # Copy only the known build outputs. Never import the user's settings or third-party mods.
        packages = ["bmultiplayer", *self.party.extras]
        if self.party.gameplay:
            packages.append("gameplay-enhancements")
        for package in packages:
            shutil.copytree(self.party.mods / package, mods / package)
        shutil.copytree(self.party.mods / "bundled", mods / "bundled")
        shutil.copytree(self.party.profiles, self.root / "storage")
        config = {
            "cinematics": {"skip_intros": True},
            "display": {"display_mode": "borderless", "vsync": False, "hdr_output": False,
                        "fps_cap": 30 if host else self.party.guest_fps, "color_depth": 8, "width": 800, "height": 600, "render_percent": 35},
            "interface": {"fps_counter": False, "pause_unfocused": True},
        }
        if bindings:
            config["input_bmultiplayer"] = bindings
        settings = {"bfoundry/settings.json": config}
        if not lobby:
            settings["bmultiplayer/session.json"] = {
                **(rules or {}), "role": "host" if host else "guest", "address": "127.0.0.1", "port": port, "name": self.name,
            }
        if "bgraphics" in packages:
            settings["bgraphics/settings.json"] = {"bgraphics": {
                "shaders": False, "rt_enabled": False, "upscalers_frame_generation": False, "upscalers_upscaler": 0,
            }}
        for relative, data in settings.items():
            path = mods / "data" / relative
            path.parent.mkdir(parents=True)
            path.write_text(json.dumps(data))
        enabled = {json.loads(m.read_text())["uuid"]: True for m in mods.glob("*/mod.json")}
        (mods / "enabled.json").write_text(json.dumps({"enabled": enabled}))

    def start(self, host, lobby, port, settings, disc, bindings, rules):
        self.prepare(host, lobby, port, bindings, rules)
        if settings is not None:
            assert self.party.gameplay
            path = self.root / "mods/data/gameplay-enhancements/settings.json"
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(json.dumps({"gameplay-enhancements": settings}))
        self.runtime = tempfile.TemporaryDirectory(prefix="bmultiplayer-")
        runtime = self.runtime.name
        self.env = os.environ.copy()
        for key in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "PIPEWIRE_REMOTE", "GAMESCOPE_WAYLAND_DISPLAY"):
            self.env.pop(key, None)
        self.env.update(XDG_RUNTIME_DIR=runtime, XDG_STATE_HOME=f"{runtime}/state",
                        DBUS_SESSION_BUS_ADDRESS=f"unix:path={runtime}/bus", PIPEWIRE_RUNTIME_DIR=runtime,
                        SDL_VIDEO_DRIVER="x11", SDL_AUDIO_DRIVER="dummy", MANGOHUD="0",
                        SDL_JOYSTICK_HIDAPI="0", SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT="0xFFFF/0xFFFF")
        exe = self.party.runner / "out/build/linux-release/bin/brunner"
        command = ["gamescope", "--backend", "headless", "-W", "800", "-H", "600",
                   "-w", "800", "-h", "600", "-r", "30", "--", sys.executable, str(Path(__file__).resolve()),
                   str(exe), f"--game={disc}", f"--mods={self.root / 'mods'}",
                   f"--hdd={self.root / 'storage'}", "--gpu-threads=2", f"--debug-http={self.port}"]
        if not self.party.release:
            command.append("--debug-write")
        with self.log.open("w") as log:
            self.server = subprocess.Popen(command, env=self.env, cwd=self.root,
                                           start_new_session=True, stdout=log, stderr=subprocess.STDOUT)
        self.wait(lambda: "error" not in self.call("status"), "start debugger", 30)
        self.pid, display = json.loads((self.root / "window.json").read_text())
        self.env.update(display)
        self.display = display["DISPLAY"]
        assert all(c is self or c.display != self.display for c in self.party.clients)
        print(f"{self.name} PID {self.pid} on isolated display {self.display}", flush=True)

    def close(self):
        if self.server:
            if self.server.poll() is None:
                with contextlib.suppress(ProcessLookupError):
                    os.kill(self.pid or self.server.pid, signal.SIGTERM)
            try:
                self.server.wait(6)
            except subprocess.TimeoutExpired:
                with contextlib.suppress(ProcessLookupError):
                    os.killpg(self.server.pid, signal.SIGTERM)
                with contextlib.suppress(subprocess.TimeoutExpired):
                    self.server.wait(3)
            with contextlib.suppress(ProcessLookupError):
                os.killpg(self.server.pid, signal.SIGKILL)
            self.server.wait(3)
            self.server = None
        if self.runtime:
            self.runtime.cleanup()
        self.party.clients.remove(self)

    def lines(self):
        return self.log.read_text(errors="replace")

    def call(self, command, **args):
        try:
            # The debugger explicitly cancels an unclaimed job after 300 ms. During
            # startup a busy title can miss that window. Never repeat a dispatched job.
            for attempt in range(6):
                code, data = self.party.request(self.port, command, args)
                if code != 503 or data != {"error": "title unavailable, command cancelled"}:
                    break
                time.sleep(.05)
        except (OSError, ValueError) as error:
            return {"error": str(error)}
        return data if code == 200 else {"error": f"{code} {data}"}

    def probe(self, action="status", **args):
        result = self.call("bmultiplayer.scenario", action=action, **args)
        if "error" in result:
            raise RuntimeError(f"{self.name} {action} {result}\n{self.lines()[-1600:]}")
        return result

    def wait(self, check, description, limit=40):
        end = time.monotonic() + limit
        while time.monotonic() < end:
            for client in self.party.clients:
                if client.server.poll() is not None:
                    raise RuntimeError(f"{client.name} exited during {description}\n{client.lines()[-1400:]}")
            value = check()
            if value:
                return value
            time.sleep(.09)
        raise TimeoutError(f"{self.name} failed to {description}\n{self.call('mission')}\n{self.lines()[-1200:]}")

    def logged(self, message, limit=40):
        self.wait(lambda: message in self.lines(), message, limit)

    def enter(self, level=0, unit=1, difficulty=0):
        result = self.call("scenario", level=level, unit=unit, difficulty=difficulty,
                           ignore=True, invulnerable=True, restart=True)
        if "error" in result:
            raise RuntimeError(f"{self.name} failed to enter {level}/{unit} {result}\n{self.lines()[-1400:]}")
        self.wait(lambda: self.call("mission").get("scenario", {}).get("step") == "ready", "start mission", 75)

    def boot(self, limit=35):
        next_press = 0

        def ready():
            nonlocal next_press
            page = self.call("pages").get("current", "").lower()
            if page.startswith("blacktitlemenu") or self.call("mission").get("mission"):
                return True
            if page in ("pressstart", "introcredits", "blackintrosequence", "operatorprofile",
                        "profileoptions", "memcardslots") and time.monotonic() > next_press:
                self.key("Return")
                next_press = time.monotonic() + .74
            return False

        self.wait(ready, "select profile", limit)

    def join(self):
        self.boot()
        self.logged("multiplayer: restored ", 50)
        assert self.call("player", action="invulnerable", enabled=True).get("ok")

    def move(self, position, heading=0.0):
        result = self.call("player", action="move", position=position, heading=heading)
        if not result.get("ok"):
            raise RuntimeError(result)

    def look(self, heading, pitch=0):
        """Turn the active player in radians, then let the native camera catch up."""
        assert self.probe("look", heading=heading, pitch=pitch)["adjusted"]
        time.sleep(.3)

    def shot(self, name):
        """Capture the headless compositor only."""
        assert self.display and self.env["XDG_RUNTIME_DIR"] == self.runtime.name
        path = self.root / (name + ".png")
        subprocess.run(["gamescopectl", "screenshot", str(path)], env=self.env, check=True, timeout=5)
        self.wait(lambda: path.exists() and path.stat().st_size > 100, "save capture", 4)

    @contextlib.contextmanager
    def xinput(self):
        """Only open this game's private X server for input."""
        assert self.display and self.display.startswith(":") and self.display != ":0"
        lib = ctypes.CDLL("libX11.so.6")
        xtest = ctypes.CDLL("libXtst.so.6")
        lib.XOpenDisplay.restype = ctypes.c_void_p
        d = ctypes.c_void_p(lib.XOpenDisplay(self.display.encode()))
        if not d:
            raise RuntimeError(f"Private X display {self.display} did not open")
        try:
            yield lib, xtest, d
        finally:
            lib.XCloseDisplay(d)

    def point(self, x, y):
        """Move the pointer on the 800 by 600 test display."""
        with self.xinput() as (lib, xtest, d):
            xtest.XTestFakeMotionEvent(d, -1, x, y, 0)
            lib.XSync(d, 0)
        time.sleep(.3)

    def key(self, name, hold=.14):
        """Press one control or a tuple of simultaneous controls on this game's private X server."""
        names = name if isinstance(name, tuple) else (name,)
        with self.xinput() as (lib, xtest, d):
            pressed = []
            try:
                for part in names:
                    event = xtest.XTestFakeButtonEvent if part == "Mouse1" else xtest.XTestFakeKeyEvent
                    code = 1 if part == "Mouse1" else lib.XKeysymToKeycode(d, lib.XStringToKeysym(part.encode()))
                    if not code:
                        raise ValueError(part)
                    event(d, code, 1, 0)
                    pressed.append((event, code))
                lib.XSync(d, 0)
                time.sleep(hold)
            finally:
                for event, code in reversed(pressed):
                    event(d, code, 0, 0)
                lib.XSync(d, 0)
            time.sleep(.12)


if __name__ == "__main__" and len(sys.argv) > 1:
    launch()
