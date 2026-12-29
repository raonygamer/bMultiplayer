"""Independent bRunner clients for live campaign tests on a Linux development build."""

import contextlib
import ctypes
import errno
import json
import math
import os
import re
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
import zipfile


def archive_manifests(path):
    """Read only the labels needed for test assertions. Leave the entire package to the runner."""
    def manifest(archive):
        entry = archive.getinfo("mod.json")
        if entry.file_size > 1024 * 1024:
            raise ValueError(f"Oversized manifest in {path}")
        return json.loads(archive.read(entry))

    with zipfile.ZipFile(path) as archive:
        if path.suffix.lower() == ".bmod":
            yield manifest(archive)
            return
        for entry in archive.infolist():
            if not entry.is_dir() and entry.filename.lower().endswith(".bmod"):
                with archive.open(entry) as stream, zipfile.ZipFile(stream) as package:
                    yield manifest(package)


def room_sockets(exclude=0):
    """Reserve the same loopback port on both transports, away from the room being proxied."""
    for _ in range(32):
        with contextlib.ExitStack() as sockets:
            listener = sockets.enter_context(socket.socket(socket.AF_INET, socket.SOCK_STREAM))
            listener.bind(("127.0.0.1", 0))
            address = listener.getsockname()
            if address[1] == exclude:
                continue
            packets = sockets.enter_context(socket.socket(socket.AF_INET, socket.SOCK_DGRAM))
            try:
                packets.bind(address)
            except OSError as error:
                if error.errno == errno.EADDRINUSE:
                    continue
                raise
            sockets.pop_all()
            return listener, packets
    raise OSError("No shared loopback TCP/UDP port available")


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

    def __init__(self, root, runner, mods, disc, profiles, guest_fps=30, release=False):
        self.root = root
        self.runner = runner
        self.disc = disc
        self.profiles = profiles
        self.guest_fps = guest_fps
        self.release = release
        self.audio = None
        sources = [mods] if isinstance(mods, Path) else mods
        self.folder = sources[0] if len(sources) == 1 and sources[0].is_dir() else None
        self.archives = []
        if self.folder:
            packages = ["bmultiplayer"]
            self.manifests = {name: json.loads((self.folder / name / "mod.json").read_text()) for name in packages}
        else:
            if len({path.name for path in sources}) != len(sources):
                raise ValueError("Archive filenames must be distinct")
            expected = {"bfoundry", "bmultiplayer"}
            identifiers = set()
            self.manifests = {}
            # Share only private, immutable copies. A full room can otherwise fill a temporary
            # filesystem with eight copies of the same universal pack.
            packages = self.root / "packages"
            packages.mkdir()
            for source in sources:
                if not source.is_file() or source.suffix.lower() not in (".bmod", ".bpack"):
                    raise ValueError(f"Use one staging directory or a list of trusted packages, got {source}")
                path = packages / source.name
                shutil.copyfile(source, path)
                path.chmod(0o400)
                self.archives.append(path)
                # Only the read-only release scenario opts into a complete, explicitly supplied pack.
                complete = self.release and path.suffix.lower() == ".bpack"
                for info in archive_manifests(path):
                    name = info["id"]
                    if (not complete and name not in expected) or name in self.manifests or info["uuid"] in identifiers:
                        raise ValueError(f"Unexpected or duplicate test package {name}")
                    identifiers.add(info["uuid"])
                    self.manifests[name] = info
            if not expected <= self.manifests.keys():
                raise ValueError("Provide both bFoundry and bMultiplayer")
            del self.manifests["bfoundry"]
        self.clients = []
        self.request = runpy.run_path(str(runner / "packages/bFoundry/tools/debug-client.py"))["request"]
        listener, packets = room_sockets()
        with listener, packets:
            self.port = listener.getsockname()[1]

    def __enter__(self):
        self.stop_signal = None
        self.handlers = {event: signal.signal(event, self.request_stop)
                         for event in (signal.SIGTERM, signal.SIGHUP, signal.SIGINT)}
        self.token = os.environ.get("BRUNNER_DEBUG_TOKEN")
        os.environ["BRUNNER_DEBUG_TOKEN"] = secrets.token_hex(32)
        return self

    def request_stop(self, event, _frame):
        """Defer cancellation until the launcher owns any child being started."""
        if self.stop_signal is None:
            self.stop_signal = event

    def check_stop(self):
        if self.stop_signal is not None:
            raise SystemExit(128 + self.stop_signal)

    def __exit__(self, error, *_):
        try:
            with contextlib.ExitStack() as cleanup:
                for client in self.clients:
                    cleanup.callback(client.close)
        finally:
            if self.token is None:
                os.environ.pop("BRUNNER_DEBUG_TOKEN", None)
            else:
                os.environ["BRUNNER_DEBUG_TOKEN"] = self.token
            for event, handler in self.handlers.items():
                signal.signal(event, handler)
        if error is None:
            self.check_stop()

    def add(self, name, host=False, lobby=False, port=None, disc=None, bindings=None, rules=None, cheats=False):
        self.check_stop()
        client = Client(self, name)
        self.clients.append(client)
        client.start(host, lobby, self.port if port is None else port, disc or self.disc, bindings, rules, cheats)
        return client


class PlayerDown(RuntimeError):
    """The server requires a rescue before the guest can move again."""


class Client:
    """Wrap the native debugger and XTest input, including the child process group."""

    def __init__(self, party, name):
        self.party = party
        self.name = name
        self.root = Path(tempfile.mkdtemp(prefix="peer-", dir=party.root))
        listener, packets = room_sockets(party.port)
        with listener, packets:
            self.port = listener.getsockname()[1]
        self.server = None
        self.pid = None
        self.runtime = None
        self.display = None
        self.log = self.root / "runner.log"

    def prepare(self, host, lobby, port, bindings, rules=None):
        mods = self.root / "mods"
        mods.mkdir()
        # Copy only the known build outputs. Never import the user's settings or third-party mods.
        packages = self.party.manifests
        if self.party.folder:
            for package in (*packages, "bundled"):
                shutil.copytree(self.party.folder / package, mods / package)
        else:
            for source in self.party.archives:
                try:
                    os.link(source, mods / source.name)
                except OSError:
                    shutil.copy2(source, mods / source.name)
        shutil.copytree(self.party.profiles, self.root / "storage")
        config = {
            "cinematics": {"skip_intros": True},
            "display": {"display_mode": "borderless", "vsync": False, "hdr_output": False,
                        "fps_cap": 30 if host else self.party.guest_fps, "color_depth": 8, "width": 800, "height": 600, "render_percent": 35},
            "interface": {"fps_counter": False, "pause_unfocused": True},
            "runner_updates": {"automatic": False},
        }
        if bindings:
            config["input_bmultiplayer"] = bindings
        settings = {"bfoundry/settings.json": config}
        if not lobby:
            settings["bmultiplayer/session.json"] = {
                "role": "host" if host else "guest", **(rules or {}), "address": "127.0.0.1", "port": port, "name": self.name,
            }
        for relative, data in settings.items():
            path = mods / "data" / relative
            path.parent.mkdir(parents=True)
            path.write_text(json.dumps(data))
        enabled = {info["uuid"]: True for info in packages.values()}
        (mods / "enabled.json").write_text(json.dumps({"enabled": enabled}))

    def start(self, host, lobby, port, disc, bindings, rules, cheats):
        self.host = host
        self.prepare(host, lobby, port, bindings, rules)
        self.runtime = tempfile.TemporaryDirectory(prefix="bmultiplayer-")
        runtime = self.runtime.name
        self.env = os.environ.copy()
        for key in ("DISPLAY", "WAYLAND_DISPLAY", "XAUTHORITY", "PIPEWIRE_REMOTE", "GAMESCOPE_WAYLAND_DISPLAY"):
            self.env.pop(key, None)
        self.env.update(XDG_RUNTIME_DIR=runtime, XDG_DATA_HOME=str(self.root / "private"), XDG_STATE_HOME=f"{runtime}/state",
                        DBUS_SESSION_BUS_ADDRESS=f"unix:path={runtime}/bus", PIPEWIRE_RUNTIME_DIR=runtime,
                        SDL_VIDEO_DRIVER="x11", SDL_AUDIO_DRIVER="dummy", MANGOHUD="0",
                        SDL_JOYSTICK_HIDAPI="0", SDL_GAMECONTROLLER_IGNORE_DEVICES_EXCEPT="0xFFFF/0xFFFF")
        exe = self.party.runner / "out/build/linux-release/bin/brunner"
        dedicated = host and (rules or {}).get("role") == "dedicated"
        command = [str(exe), f"--game={disc}", f"--mods={self.root / 'mods'}",
                   f"--hdd={self.root / 'storage'}", f"--debug-http={self.port}"]
        if self.party.audio and not dedicated:
            self.env.update(self.party.audio(self))
        if dedicated:
            command.append("--headless")
        else:
            command = ["gamescope", "--backend", "headless", "-W", "800", "-H", "600",
                       "-w", "800", "-h", "600", "-r", "30", "--", sys.executable, str(Path(__file__).resolve()),
                       *command, "--gpu-threads=2"]
        if cheats:
            command.append("--cheats")
        if not self.party.release:
            command.append("--debug-write")
        with self.log.open("w") as log:
            self.server = subprocess.Popen(command, env=self.env, cwd=self.root,
                                           stdin=subprocess.PIPE if dedicated else subprocess.DEVNULL,
                                           start_new_session=True, stdout=log, stderr=subprocess.STDOUT)
        self.wait(lambda: "error" not in self.call("status"), "start debugger", 30)
        if dedicated:
            self.pid = self.server.pid
            self.logged("headless: null renderer, silent mixer, no local input devices")
            assert "graphics: Vulkan" not in self.lines()
            print(f"{self.name} PID {self.pid} without a display", flush=True)
            return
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
            if self.server.stdin:
                self.server.stdin.close()
            self.server = None
        if self.runtime:
            self.runtime.cleanup()
        self.party.clients.remove(self)

    def command(self, line):
        """Write to a dedicated process through its real local operator console."""
        assert self.server.stdin and "\n" not in line
        self.server.stdin.write((line + "\n").encode("ascii"))
        self.server.stdin.flush()

    def invitation(self, private=True):
        """Request a single connection link without echoing it in the test transcript."""
        self.command("invite")
        prefix = "black://invite/" if private else "black://server/"
        self.logged(prefix, 10)
        return next(line.strip() for line in self.lines().splitlines() if line.startswith(prefix))

    def tail(self):
        """Hide any operator links when reporting a failed check."""
        return re.sub(r"black://[^\s]+", "[server link]", self.lines())[-1400:]

    def lines(self):
        return self.log.read_text(errors="replace")

    def call(self, command, **args):
        self.party.check_stop()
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
        if action == "down" and not self.host:
            server = next(client for client in self.party.clients if client.host and client.server)
            slot = self.probe("lobby")["slot"]
            assert server.probe("defeat", slot=slot)["ok"]
            self.wait(lambda: self.probe().get("state") in (2, 3), "receive server defeat")
            return self.probe()
        result = self.call("bmultiplayer.scenario", action=action, **args)
        if "error" in result:
            raise RuntimeError(f"{self.name} {action} {result}\n{self.lines()[-1600:]}")
        return result

    def wait(self, check, description, limit=40):
        end = time.monotonic() + limit
        while time.monotonic() < end:
            self.party.check_stop()
            for client in self.party.clients:
                if client.server.poll() is not None:
                    raise RuntimeError(f"{client.name} exited during {description}\n{client.tail()}")
            value = check()
            if value:
                return value
            time.sleep(.09)
        raise TimeoutError(f"{self.name} failed to {description}\n{self.call('mission')}\n{self.tail()}")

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

    def move(self, position, heading=0.0, *, script=None):
        """Wait for the server correction or the specific script that took control first."""
        if not self.host and not self.party.release:
            slot = self.probe("lobby")["slot"]
            server = next((client for client in self.party.clients if client.host and client.server), None)
            if server and 0 < slot <= 8:
                yaw = math.remainder(math.degrees(heading), 360)
                before = self.lines().count("multiplayer: regrouped by server placement")
                if not server.probe("placement", slot=slot, point=position[:3], yaw=yaw)["ok"]:
                    state = server.probe("locomotion", slot=slot)
                    if state.get("down"):
                        raise PlayerDown(f"{self.name} fell before placement in slot {slot}")
                    raise AssertionError(("server refused placement", slot, position, state))

                def arrived():
                    if self.lines().count("multiplayer: regrouped by server placement") > before:
                        return True
                    # A lethal round can supersede an accepted placement before
                    # the first correction reaches the guest.
                    if server.probe("locomotion", slot=slot).get("down"):
                        raise PlayerDown(f"{self.name} fell during placement in slot {slot}")
                    if script is None:
                        return False
                    # The last objective can launch the results sequence before
                    # UDP delivers a position to the outgoing controller.
                    return any(row["id"] == script and not row["armed"]
                               for row in self.probe("areas", scripts=True).get("areas", ()))

                self.wait(arrived, "apply server placement", 8)
                return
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
        self.party.check_stop()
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

    @contextlib.contextmanager
    def holding(self, name):
        """Hold real controls on this game's private X server and always release them."""
        names = name if isinstance(name, tuple) else (name,)
        with self.xinput() as (lib, xtest, d):
            pressed = []
            try:
                for part in names:
                    button = {"Mouse1": 1, "Mouse3": 3}.get(part)
                    event = xtest.XTestFakeButtonEvent if button else xtest.XTestFakeKeyEvent
                    code = button or lib.XKeysymToKeycode(d, lib.XStringToKeysym(part.encode()))
                    if not code:
                        raise ValueError(part)
                    event(d, code, 1, 0)
                    pressed.append((event, code))
                lib.XSync(d, 0)
                yield
            finally:
                for event, code in reversed(pressed):
                    event(d, code, 0, 0)
                lib.XSync(d, 0)

    def key(self, name, hold=.14):
        """Press one control or a tuple of simultaneous controls."""
        with self.holding(name):
            time.sleep(hold)
        time.sleep(.12)


if __name__ == "__main__" and len(sys.argv) > 1:
    launch()
