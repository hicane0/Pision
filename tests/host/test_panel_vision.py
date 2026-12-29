# SPDX-License-Identifier: GPL-3.0-or-later
"""Check panel.py's look, pinch and drag: the 'IXNI' records kernel/vision_input.cpp reads."""
import contextlib
import io
import os
import signal
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import unittest
from pathlib import Path
from unittest.mock import MagicMock, patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tools"))
import panel

RECORDS = {struct.calcsize(f): f for f in ("<2I20f", "<2IQ13f", "<5I")}
AT_REST = 32  # said of a head that has not moved


def run(*argv):
    """The records the commands send, where the port is no device's."""
    sent = []
    sock = MagicMock()
    sock.sendall.side_effect = lambda data: sent.append(struct.unpack(RECORDS[len(data)], data))
    clock = [0.0]
    with patch.object(panel.socket, "create_connection", return_value=sock), patch.object(
            panel, "Frames") as frames, patch.object(panel, "behind", return_value=None), patch.object(
            panel.time, "monotonic", lambda: clock[0]), patch.object(
            panel.time, "sleep", lambda s: clock.__setitem__(0, clock[0] + s)):
        frames.return_value.cond = threading.Condition()
        panel.main(list(argv))
    return sent


# A device that is this computer: what is pushed goes to a directory here, and its shell is the one here.
ADB = r'''#!/usr/bin/env python3
import os, shutil, subprocess, sys
d, a = os.path.dirname(os.path.abspath(__file__)), sys.argv[1:]
open(d + "/adb.log", "a").write(" ".join(a) + "\n")
if a == ["forward", "--list"]:
    print("OTHER tcp:1 tcp:27042\nHEADSET tcp:27142 tcp:" + open(d + "/port").read())
elif a[:3] == ["-s", "HEADSET", "push"]:
    shutil.copy(a[3], d + "/" + os.path.basename(a[4]))
elif a[:3] == ["-s", "HEADSET", "shell"]:
    # Give the test its own group to pause, before the shell starts the player.
    os.setsid()
    with open(d + "/group", "w") as group:
        print(os.getpgrp(), file=group)
    sys.exit(subprocess.call(["sh", "-c", a[3].replace("/data/local/tmp", d)]))
else:
    sys.exit("adb: " + " ".join(a))
'''


class Device(unittest.TestCase):
    """Behind an adb forward tools/panel-play.c plays them, beside pictures nobody reads."""

    def setUp(self):
        scratch = tempfile.TemporaryDirectory()
        self.addCleanup(scratch.cleanup)
        self.d = Path(scratch.name)
        program = self.d / "built"
        subprocess.run(["cc", "-O2", "-Wall", "-Wextra", "-Werror", "-o", program, panel.__file__[:-len(".py")] + "-play.c"], check=True)
        (self.d / "adb").write_text(ADB)
        (self.d / "adb").chmod(0o755)
        self.server = socket.create_server(("127.0.0.1", 0))
        self.addCleanup(self.server.close)
        (self.d / "port").write_text(str(self.server.getsockname()[1]))
        self.came = []
        self.hold = False
        for p in (patch.object(panel, "player", return_value=str(program)),
                  patch.dict(os.environ, {"PATH": f"{self.d}:{os.environ['PATH']}", "IDROID_PANEL_PORT": "27142"})):
            p.start()
            self.addCleanup(p.stop)

    def ikernel(self):
        s, _ = self.server.accept()
        over = threading.Event()

        def pictures():
            with contextlib.suppress(OSError):
                while not over.is_set():
                    s.sendall(bytes(1 << 22))
        writer = threading.Thread(target=pictures, daemon=True)
        writer.start()
        while data := s.recv(88, socket.MSG_WAITALL):
            self.came.append((time.monotonic(), struct.unpack(RECORDS[len(data)], data)))
            if self.hold and len(self.came) == 1:
                # Only the first record proves the player's clock has started. Launch can take longer than a pinch.
                group = int((self.d / "group").read_text())
                os.killpg(group, signal.SIGSTOP)
                try:
                    time.sleep(0.5)
                finally:
                    os.killpg(group, signal.SIGCONT)
        over.set()
        writer.join()
        s.close()

    def play(self, *argv):
        guest = threading.Thread(target=self.ikernel, daemon=True)
        guest.start()
        said = io.StringIO()
        try:
            with contextlib.redirect_stdout(said):
                panel.main(list(argv))
        finally:
            guest.join(5)
        self.assertFalse(guest.is_alive())
        return said.getvalue()

    def test_played_there_in_one_go(self):
        argv = "look", "0.4", "0.55", "0.6", "sleep", "0.2", "pinch", "0.4", "0.55"
        said = self.play(*argv)
        self.assertIn(f"{len(self.came)} records played on the device", said)
        self.assertEqual([r for _, r in self.came], run(*argv))
        fingers = [t for t, r in self.came if r[1] == AT_REST | 3]
        self.assertTrue(0.2 < fingers[-1] - fingers[0] < 0.4, fingers)
        self.assertTrue(1.1 < fingers[0] - self.came[0][0] < 1.5)
        words = (self.d / "adb.log").read_text().splitlines()
        self.assertEqual([w.split()[2 if w[0] == "-" else 0] for w in words], ["forward", "push", "shell"])
        self.assertEqual(list(self.d.glob("panel-play*")), [])

    def test_a_pinch_that_was_held_up_does_not_count(self):
        self.hold = True
        with self.assertRaises(SystemExit) as caught:
            self.play("pinch", "0.4", "0.55")
        self.assertIn("held up", str(caught.exception))

    def test_nobody_there(self):
        self.server.close()
        with self.assertRaises(SystemExit) as caught:
            panel.main(["pinch", "0.4", "0.55"])
        self.assertIn("nobody serves the panel link", str(caught.exception))

    def test_a_port_that_is_no_devices(self):
        self.assertEqual(panel.behind(1), ("OTHER", 27042))
        self.assertIsNone(panel.behind(27042))
        with patch.dict(os.environ, {"PATH": "/nowhere"}):
            self.assertIsNone(panel.behind(27142))


class PanelVisionTest(unittest.TestCase):
    def assertNear(self, got, want):
        for a, b in zip(got, want, strict=True):
            self.assertAlmostEqual(a, b, places=5)

    def test_look(self):
        sent = run("look", "0.75", "0.25", "0.2")
        self.assertGreater(len(sent), 4)
        self.assertEqual(len(set(sent)), 1)
        magic, flags, *f = sent[0]
        self.assertEqual((magic, flags), (0x494E5849, AT_REST | 1))
        # The head, the direction, the hand at rest: tests/host/visioninputtest.cpp has the same.
        self.assertNear(f[:3], (0, 0, 0))
        self.assertNear(f[3:6], (0.5, 0.5 * 0.5625, -1))
        self.assertNear(f[6:13], (0.2, -0.4, -0.4, 0, 0, 0, 1))

    def test_pinch_is_at_what_the_eyes_rest_on(self):
        sent = run("pinch", "0.4", "0.55")
        flags = [r[1] for r in sent]
        first, last = flags.index(AT_REST | 3), len(flags) - 1 - flags[::-1].index(AT_REST | 3)
        self.assertTrue(first > 0 and last < len(flags) - 1)
        self.assertEqual(set(flags[first:last + 1]), {AT_REST | 3})
        self.assertEqual(set(flags[:first] + flags[last + 1:]), {AT_REST | 1})
        self.assertEqual(len({r[2:] for r in sent}), 1)

    def test_drag_moves_the_hand_and_not_the_eyes(self):
        sent = run("drag", "0.75", "0.5", "0.25", "0.25", "0.3")
        self.assertEqual(len({r[2:8] for r in sent}), 1)
        # As far as visioninputtest.cpp's drag between the same points.
        self.assertNear(sent[-1][8:11], (0.2 - 0.5 * 2 * 1.2, -0.4 + 0.25 * 2 * 0.5625 * 1.2, -0.4))
        self.assertEqual((sent[0][1], sent[-1][1]), (AT_REST | 1,) * 2)
        moving = [r for r in sent if r[1] == AT_REST | 3]
        self.assertGreater(len(moving), 10)
        self.assertEqual([r[8] for r in moving], sorted((r[8] for r in moving), reverse=True))

    def test_head(self):
        turned, moved = run("head", "90", "head", "0", "0.1", "-0.2", "0.3")
        # A pose in visionOS's world, at the time it arrives.
        self.assertEqual(turned[:3], (0x50485849, 4, 0))
        self.assertNear(turned[3:], (0, 0, 0, 0, 0.5 ** 0.5, 0, 0.5 ** 0.5, *(0,) * 6))
        self.assertNear(moved[3:], (0.1, -0.2, 0.3, 0, 0, 0, 1, *(0,) * 6))

    def test_worn(self):
        self.assertEqual(run("worn", "yes", "worn", "no", "worn", "ask"), [(0x57565849, a, 0, 0, 0) for a in (4, 2, 3)])

    def test_bad_arguments(self):
        for argv in (["look", "0.5"], ["pinch", "0.5", "2"], ["drag", "0", "0", "1"], ["look", "0.5", "0.5", "0"],
                     ["head"], ["head", "20", "1"], ["way", "arkitd"], ["worn"], ["worn", "arkitd"]):
            with self.subTest(argv=argv), self.assertRaises(SystemExit) as caught:
                run(*argv)
            self.assertEqual(caught.exception.code, panel.__doc__)


if __name__ == "__main__":
    unittest.main()
