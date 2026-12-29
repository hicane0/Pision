#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Runs tools/vision_tour.py against a visionOS and a headset that are none: a panel link that draws a
Home View and windows as plain shapes, and an `adb` whose files are in a scratch directory. The parts run side by side, about a minute."""

import contextlib
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import vision_tour as tour  # noqa: E402

V = tour.panel.vision_view()
W, H = 640, 360
FAKE_ADB = r'''#!/usr/bin/env python3
import json, os, re, subprocess, sys, time
d = os.environ["STAND_IN"]
state = json.load(open(d + "/state.json"))
a = sys.argv[1:]
open(d + "/adb.log", "a").write(" ".join(a) + "\n")
if a[0] == "forward":
    sys.exit(0)
line = " ".join(a[1:])
if line == "cat /proc/meminfo":
    print("MemTotal: 15000000 kB\nMemAvailable: %d kB" % (state["free"] * 1024))
elif line == "dumpsys battery":
    print("  level: 80\n  temperature: 350")
elif line.startswith("ps "):
    print("PID UID CMD")
    for p, n in state["ps"].items():
        print(p, 10123, n)
    print("1 0 init")
elif line == "input keyevent KEYCODE_WAKEUP":
    pass
elif line.startswith("am "):
    open(d + "/am", "a").write(line + "\n")
    if "force-stop" in line:
        open(d + "/stopped", "w").write("1")
        time.sleep(0.3)
elif line.startswith("run-as "):
    m = re.match(r"run-as \S+ sh -c (.*)", line, re.S)
    script = subprocess.run(["sh", "-c", "printf %s " + m.group(1)], capture_output=True, text=True).stdout
    if script == "id -u":
        print(10123)
    elif script.startswith("kill -9 "):
        open(d + "/kill", "a").write(script.split()[-1] + "\n")
    else:
        sys.exit(subprocess.run(["sh", "-c", script], cwd=d + "/app").returncode)
else:
    sys.exit("fake adb: " + line)
'''


class VisionOS(threading.Thread):
    """What the tour sees: a Home View, windows, processes and logs."""

    def __init__(self, d, port):
        super().__init__(daemon=True)
        self.d, self.lock = d, threading.Lock()
        self.view, self.page, self.window = "home", "page1", None
        self.free, self.next_pid = 6000, 500
        self.ps = {"100": "launchd", "101": "backboardd", "102": "wakeboardd", "103": "SurfBoard", "104": "RealityLauncher"}
        self.down = None
        self.typed, self.heads, self.opened = 0, [], []
        self.seq, self.cut_at, self.cut = 0, None, 0
        self.closing = threading.Event()
        self.clients, self.windows = [], []
        self.save()
        self.server = socket.create_server(("127.0.0.1", port))
        self.server.settimeout(0.05)

    def save(self):
        kill = Path(self.d, "kill")
        if kill.exists():
            for pid in kill.read_text().split():
                name = self.ps.pop(pid, None)
                if name:
                    self.log("ikernel.log", f"ikernel: pid 9 (/x/{name}, host {pid}) ended without notice: host signal 9")
            kill.unlink()
        if Path(self.d, "stopped").exists():
            self.ps = {}
        tmp = Path(self.d, "state.new")
        tmp.write_text(json.dumps({"free": self.free, "ps": self.ps}))
        os.replace(tmp, Path(self.d, "state.json"))

    def log(self, name, text):
        with open(Path(self.d, "app/files/vision", name), "a") as f:
            f.write(text + "\n")

    def spawn(self, name):
        self.next_pid += 1
        self.ps[str(self.next_pid)] = name[:15]
        return str(self.next_pid)

    def picture(self):
        px = bytearray(b"\0\0\0\xff" * (W * H))

        def box(x, y, w, h, colour):
            for row in range(max(0, int((y - h / 2) * H)), min(H, int((y + h / 2) * H))):
                a, b = max(0, int((x - w / 2) * W)), min(W, int((x + w / 2) * W))
                px[(row * W + a) * 4:(row * W + b) * 4] = bytes((*colour, 255)) * (b - a)
        if self.view == "home":
            shift = {"page1": 0, "page2": 1, "folder": 2, "folder2": 3}[self.page]
            places = tour.PLACES if self.page == "page1" else tour.PLACES[:12 - 2 * shift]
            for i, (x, y) in enumerate(places):
                box(x, y, 0.045, 0.08, ((i * 53 + shift * 90) % 200 + 55, (i * 97) % 200 + 55, (shift * 120 + i * 31) % 256))
        elif self.window:
            n = sum(map(ord, self.window)) % 100
            box(0.5, 0.5, 0.5, 0.5, (120 + n, 140, 200 - n))
        return bytes(px)

    def open_app(self, name):
        self.opened.append(name)
        if name == self.cut_at:
            self.cut += 1
        program = tour.APPS[name][2]
        if name == "Mail":  # starts and never shows
            self.spawn(program)
            self.view, self.window = "app", None
            return
        pid = self.spawn(program)
        self.view, self.window = "app", None

        def later():
            if self.closing.wait(1):
                return
            with self.lock:
                self.window = name
                self.log("gpu-host.log", f"gpu-host: the GPU: 101 backboardd: 60 command buffers in 1.00 s, 400.0 ms of the GPU's time (longest 9.0)")
                if name == "Photos":
                    self.log("gpu-host.log", "gpu-host: pipeline refused: client 101 backboardd, object 0x1, render pipeline fsThing: status 1")
                if name == "Safari":
                    self.free = 1500
            if name == "Music":
                if self.closing.wait(3):
                    return
                with self.lock:
                    self.ps.pop(pid, None)
                    self.view, self.page = "home", "page1"
                    self.log("ikernel.log", f"ikernel: guest process ends on signal 5 (/private/x/Music.app/Music pid 77)")
            if name == "Siri":
                if self.closing.wait(1):
                    return
                with self.lock:
                    self.ps.pop("101", None)
                    self.spawn("backboardd")
        window = threading.Thread(target=later, daemon=True)
        self.windows.append(window)
        window.start()

    def release(self, x, y, dx):
        if self.view != "home":
            return
        if abs(dx) > 0.1:
            if self.page.startswith("folder"):  # a drag beside the folder's icons does nothing
                if x < 0.6:
                    self.page = "folder2" if dx < 0 else "folder"
            else:
                self.page = "page2" if dx < 0 else "page1"
            return
        near = [i for i, (px, py) in enumerate(tour.PLACES) if abs(px - x) < 0.03 and abs(py - y) < 0.05]
        if not near:
            return
        if self.page == "page1" and near[0] == 12:
            self.page = "folder"
            return
        for name, (where, at, _) in tour.APPS.items():
            if where == self.page and at == near[0]:
                self.open_app(name)

    def record(self, magic, s):
        if magic == tour.panel.NATURAL_INPUT:
            f = struct.unpack("<I20f", tour.panel.recv_exact(s, 84))
            flags, gaze, hand = f[0], f[4:7], f[7:10]
            x, y = (gaze[0] + 1) / 2, (1 - gaze[1] / 0.5625) / 2
            if flags & 2:
                if self.down is None:
                    self.down = (x, y, hand[0])
                self.last = hand[0]
            elif self.down is not None:
                down, self.down = self.down, None
                self.release(down[0], down[1], (down[2] - self.last) / (2 * V["ViewTanX"] * V["ContentZ"]))
        elif magic == tour.panel.KEY:
            _, usage, down, _ = struct.unpack("<4I", tour.panel.recv_exact(s, 16))
            if usage == 0x40 and down:
                if self.view == "home" and self.page.startswith("folder"):
                    self.page = "page1"
                elif self.view == "home":  # as visionOS does: Home on the Home View closes it
                    self.view = "app"
                else:
                    self.view = "home"
        elif magic == tour.panel.KEYBOARD:
            tour.panel.recv_exact(s, 184)
        elif magic == tour.panel.KEYBOARD_KEY:
            tour.panel.recv_exact(s, 16)
            self.typed += 1
        elif magic == tour.panel.HEAD_POSE:
            self.heads.append(struct.unpack("<IQ13f", tour.panel.recv_exact(s, 64))[5:9])
        else:
            raise AssertionError(hex(magic))

    def serve(self, s):
        disconnected = threading.Event()

        def reader():
            try:
                while True:
                    magic, = struct.unpack("<I", tour.panel.recv_exact(s, 4))
                    with self.lock:
                        self.record(magic, s)
            except (EOFError, OSError):
                pass
            finally:
                disconnected.set()

        incoming = threading.Thread(target=reader, daemon=True)
        incoming.start()
        last, cut = None, self.cut
        try:
            # A still picture sends nothing, so a write cannot tell us that the client has gone.
            while not self.closing.is_set() and not disconnected.is_set():
                if self.cut != cut:
                    return
                with self.lock:
                    px = self.picture()
                if px != last:
                    self.seq += 1
                    s.sendall(struct.pack("<4I", tour.panel.FRAME, W, H, self.seq) + px)
                    last = px
                disconnected.wait(0.05)
        except OSError:
            pass
        finally:
            with contextlib.suppress(OSError):
                s.shutdown(socket.SHUT_RDWR)
            incoming.join()
            s.close()

    def run(self):
        with self.server:
            while not self.closing.is_set():
                # The fake device still handles shell commands between panel connections.
                with self.lock:
                    self.save()
                try:
                    s, _ = self.server.accept()
                except socket.timeout:
                    continue
                worker = threading.Thread(target=self.serve, args=(s,), daemon=True)
                self.clients.append((s, worker))
                worker.start()

    def close(self):
        # A reader can be waiting for the rest of a record with the lock that save() needs.
        self.closing.set()
        for s, _ in self.clients:
            with contextlib.suppress(OSError):
                s.shutdown(socket.SHUT_RDWR)
        # Finish accepting before joining the workers. Their readers can still start a window.
        self.join()
        for _, worker in self.clients:
            worker.join()
        for window in self.windows:
            window.join()


class Rehearsal(unittest.TestCase):
    PLAN = {"places": {"Tips": ["page2", None]},
            "Notes": ["type hello", "nonsense", "unplug", "head -30", "shot keys"]}

    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.d = d = scratch.name
        with socket.create_server(("127.0.0.1", 0)) as s:
            self.port = s.getsockname()[1]
        self.files, self.out = Path(d, "app/files/vision"), Path(d, "out")
        (self.files / "root/private/var/idroid").mkdir(parents=True)
        for name in ("ikernel.log", "gpu-host.log"):
            (self.files / name).write_text("ikernel: guest process ends on signal 5 (/old/line pid 1)\n")
        adb = Path(d, "bin/adb")
        adb.parent.mkdir()
        adb.write_text(FAKE_ADB)
        adb.chmod(0o755)
        self.env = {**os.environ, "PATH": f"{adb.parent}:{os.environ['PATH']}", "STAND_IN": d,
                    "VISION_TOUR_PORT": str(self.port)}
        self.plan = Path(d, "plan.json")
        self.plan.write_text(json.dumps(self.PLAN))

    def tool(self, command, *words, code=0):
        r = subprocess.run([sys.executable, str(ROOT / "tools/vision_tour.py"), command, str(self.out), *words],
                           env=self.env, capture_output=True, text=True, timeout=170)
        self.assertEqual(r.returncode, code, r.stdout + r.stderr)
        return r.stdout

    def guest(self):
        g = VisionOS(self.d, self.port)
        g.start()
        self.addCleanup(g.close)
        self.tool("map")
        return g

    def tour(self, *apps, **options):
        said = self.tool("tour", "--plan", str(self.plan), "--open-wait", "4", "--guard-every", "0.5", *apps, **options)
        return said, json.loads((self.out / "result.json").read_text())

    def test_disconnect_after_a_still_picture(self):
        guest = VisionOS(self.d, 0)
        guest.start()
        self.addCleanup(guest.close)
        with socket.create_connection(guest.server.getsockname(), timeout=5) as client:
            tour.panel.recv_exact(client, 16 + W * H * 4)
        # Nobody will change the picture to provoke a failed send. EOF alone must end the writer.
        connection, writer = guest.clients[0]
        writer.join(2)
        self.assertFalse(writer.is_alive())
        self.assertEqual(connection.fileno(), -1)

    def test_steps_and_an_app_that_ends(self):
        guest = self.guest()
        _, r = self.tour("Notes", "Music")
        self.assertTrue(r["Notes"]["opened"] and r["Notes"]["alive"])
        self.assertTrue(0.5 < r["Notes"]["first_picture_s"] < 2.5, r["Notes"])
        self.assertEqual(r["Notes"]["notes"], ["nonsense: no such step: nonsense"])
        self.assertEqual(guest.typed, 10)
        self.assertAlmostEqual(guest.heads[0][0], -0.2588, 3)
        self.assertTrue((self.out / "Notes-keys.png").stat().st_size > 1000)
        self.assertFalse(r["Music"]["alive"])
        self.assertEqual(r["Music"]["ended_badly"], {"Music": 1})
        self.assertTrue(all(v["home"] for v in r.values()))
        self.assertIn("2 of 2 opened", self.tool("report"))

    def test_no_picture_and_no_place(self):
        guest = self.guest()
        _, r = self.tour("Mail", "Tips", "Photos")
        self.assertEqual(guest.opened, ["Mail", "Photos"])  # the tour goes on after a failure
        self.assertFalse(r["Mail"]["opened"])
        self.assertTrue(r["Mail"]["process"])
        self.assertFalse(r["Tips"]["opened"])
        self.assertIn("place is not known", r["Tips"]["notes"][0])
        self.assertEqual(r["Photos"]["refused"], {"backboardd: render fsThing": 1})
        self.assertEqual(r["Photos"]["gpu_ms_per_s"], {"backboardd": 400})

    def test_other_pages_and_the_shell_restarted(self):
        guest = self.guest()
        _, r = self.tour("Files", "Stocks", "Siri")
        self.assertEqual(guest.opened, ["Files", "Stocks", "Siri"])
        for name in ("Files", "Stocks"):
            self.assertTrue(r[name]["opened"], name)
            self.assertEqual(r[name]["ended_badly"], {}, name)  # the tour's own kills do not count
        self.assertEqual(r["Siri"]["shell_restarted"], ["backboardd"])

    def test_link_lost(self):
        guest = self.guest()
        guest.cut_at = "TV"
        _, r = self.tour("TV", "Widgets")
        self.assertEqual(guest.opened, ["TV", "Widgets"])
        self.assertTrue(r["Widgets"]["opened"] and r["Widgets"]["home"])

    def test_start_memory_stop(self):
        # start: the app's own files are others for this start only
        Path(self.d, "state.json").write_text('{"free": 6000, "ps": {}}')
        ready = threading.Timer(3, lambda: (self.files / "root/private/var/idroid/home-ready").write_text(""))
        ready.start()
        self.addCleanup(ready.join)
        self.addCleanup(ready.cancel)
        self.tool("start", "--boot-wait", "20")
        self.assertIn("--panel-port\n27042", (self.files / "ikernel.args").read_text())
        self.assertEqual((self.files / "gpu-host.args").read_text(), "-v\n")
        self.assertIn("stop first", self.tool("start", code=1))
        Path(self.d, "stopped").unlink()
        guest = self.guest()
        said, r = self.tour("Safari", "TV", code=1)
        self.assertIn("MB of memory left", said)
        self.assertEqual(guest.opened, ["Safari"])
        self.assertIn("the tour stopped here", r["Safari"]["notes"][0])
        guest.free = 6000
        time.sleep(0.3)
        self.assertNotIn("MobileSafari", guest.ps.values())  # its memory is given back at once
        self.tool("stop")
        self.assertEqual(sorted(p.name for p in self.files.glob("*args*")), [])


if __name__ == "__main__":
    if len(sys.argv) > 1:
        unittest.main()
    # Each part has its own files and port, and mostly waits: all at the same time.
    names = unittest.TestLoader().getTestCaseNames(Rehearsal)
    parts = {n: subprocess.Popen([sys.executable, __file__, f"Rehearsal.{n}"], stdout=subprocess.PIPE,
                                 stderr=subprocess.STDOUT, text=True) for n in names}
    failed = 0
    for n, p in parts.items():
        said = p.communicate()[0]
        print(f"{'ok  ' if p.returncode == 0 else 'FAIL'} {n}" + ("" if p.returncode == 0 else "\n" + said))
        failed += p.returncode != 0
    sys.exit(1 if failed else 0)
