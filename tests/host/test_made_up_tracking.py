#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests tools/made-up-tracking.c: that it sends what visionOS asks for, when it asks, and nothing before."""
import os
import socket
import struct
import subprocess
import tempfile
import time
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
WANT, SIZE = b"IXTW", 2304


class MadeUpTracking(unittest.TestCase):
    def test_link(self):
        with tempfile.TemporaryDirectory() as t:
            tool = os.path.join(t, "made-up-tracking")
            subprocess.run([os.environ.get("CC", "cc"), "-O2", "-o", tool, os.path.join(ROOT, "tools/made-up-tracking.c"), "-lm"], check=True)
            server = socket.create_server(("127.0.0.1", 0))
            self.addCleanup(server.close)
            with subprocess.Popen([tool, str(server.getsockname()[1]), "20"], stdout=subprocess.PIPE, text=True) as sender:
                try:
                    link, _ = server.accept()
                    self.addCleanup(link.close)
                    self.talk(link)
                finally:
                    sender.kill()

    def whole(self, link, n):
        got = b""
        while len(got) < n:
            more = link.recv(n - len(got))
            self.assertTrue(more)
            got += more
        return got

    def talk(self, link):
        link.settimeout(5)
        self.assertEqual(self.whole(link, 20), struct.pack("<4s4I", WANT, 1, 0, 0, 0))
        link.settimeout(0.3)
        with self.assertRaises(TimeoutError):
            link.recv(1)  # nothing is asked for
        link.settimeout(5)
        # Among other bytes, and in two pieces.
        ask = b"IDIDxx" + struct.pack("<4s3I", WANT, 3, 1, 0)
        link.sendall(ask[:9])
        time.sleep(0.05)
        link.sendall(ask[9:])
        began, number = time.monotonic(), 0
        for _ in range(90):
            record = self.whole(link, SIZE)
            magic, version, size, kinds, n = struct.unpack_from("<4s4I", record)
            self.assertEqual((magic, version, size, kinds), (b"IXTR", 1, SIZE, 3))
            self.assertEqual(n, number + 1)
            number = n
            at, made = struct.unpack_from("<2Q", record, 32)
            self.assertTrue(20e6 < at - made < 30e6)
            self.assertEqual(record[160:256], bytes(96))  # no gaze
            self.assertEqual(struct.unpack_from("<I", record, 256)[0] & 1, 1)  # a hand
        self.assertTrue(0.8 < time.monotonic() - began < 1.4)
        link.sendall(struct.pack("<4s3I", WANT, 5, 1, 0))
        looked = 0
        for _ in range(200):
            record = self.whole(link, SIZE)
            if struct.unpack_from("<I", record, 12)[0] != 5:
                continue
            flags = struct.unpack_from("<I", record, 160)[0]
            x, y, z = struct.unpack_from("<3f", record, 160 + 36)
            self.assertAlmostEqual(x * x + y * y + z * z, 1 if flags else 0, places=4)
            looked += flags == 15
        self.assertGreater(looked, 20)
        link.sendall(struct.pack("<4s3I", WANT, 1, 1, 0))
        for _ in range(200):
            record = self.whole(link, SIZE)
            if struct.unpack_from("<I", record, 12)[0] == 1:
                break
        self.assertEqual(record[256:], bytes(2048))  # no hands
        # The head now as well: 200 a second between the records, for the moment it is sent.
        link.sendall(struct.pack("<4s3I", WANT, 9, 1, 0))
        nows, began = 0, time.monotonic()
        while time.monotonic() - began < 1:
            magic = self.whole(link, 4)
            if magic == b"IXTR":
                self.assertEqual(struct.unpack_from("<I", self.whole(link, SIZE - 4), 8)[0], 1)
                continue
            self.assertEqual(magic, b"IXHN")
            flags, _, room, *head = struct.unpack("<IQI13f", self.whole(link, 68))
            self.assertEqual((flags, room), (0x3F, 1))
            self.assertAlmostEqual(sum(v * v for v in head[3:7]), 1, 4)
            self.assertTrue(0 < sum(v * v for v in head[7:]) < 1)
            nows += 1
        self.assertTrue(150 < nows < 220)
        link.sendall(struct.pack("<4s3I", WANT, 0, 1, 0))
        link.settimeout(0.5)
        with self.assertRaises(TimeoutError):
            while True:
                self.whole(link, SIZE)


if __name__ == "__main__":
    unittest.main()
