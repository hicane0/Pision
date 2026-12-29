#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later

"""Talks to ikernel's panel link (kernel/hostlink.h) from the development machine.

  adb forward tcp:27042 tcp:27042
  tools/panel.py shot out.png              # the current frame
  tools/panel.py tap 0.5 0.5               # coordinates are 0..1 across the panel
  tools/panel.py hold 0.5 0.5 [seconds]    # press and hold (default 0.6 s)
  tools/panel.py swipe 0.5 0.98 0.5 0.4 [seconds]
  tools/panel.py key power|volup|voldown|home   # press and release a button (home: a watch's crown)
  tools/panel.py key home:1.2              # the same, held for so many seconds
  tools/panel.py type "example.com\n"      # plug in a US keyboard and type (\n: Return)
  tools/panel.py press cmd+l               # one key of that keyboard, with modifiers (globe: the next language)
  tools/panel.py crown 200                 # turn a watch's Digital Crown (negative: the other way);
                                           # visionOS's, by notches: crown 5
  tools/panel.py wake                      # press the side button if the panel is off
  tools/panel.py look 0.4 0.55 [seconds]   # visionOS: the eyes rest there, for 1 s
  tools/panel.py pinch 0.4 0.55 [seconds]  # visionOS: look there and pinch, for 0.3 s
  tools/panel.py drag 0.6 0.5 0.3 0.5 [seconds]  # visionOS: look and pinch, move the hand, let go
  tools/panel.py head 20 [x y z]           # visionOS: the head turned 20 degrees left, at x y z (0 0 0)
  tools/panel.py worn yes|no|ask           # visionOS: worn or not, whatever the headset says; ask: what it says again
  tools/panel.py watch DIR [seconds]       # saves every frame received meanwhile
  tools/panel.py rec swipe ... save DIR 5  # every 5th frame presented during the actions
  tools/panel.py listen out.wav [seconds]  # the speaker (the audio link, port 27043), for 5 s

IDROID_PANEL_PORT sets the panel port (default 27042). The audio link uses the next port.
A system scripts/boot.sh started serves the link on TCP. The app's serves it on a private
socket only, and on TCP too with `--panel-port 27042` in its files/ikernel.args.

look, pinch and drag send the eyes and the right hand as they are ('IXNI', kernel/vision_input.h). In full VR
they reach visionOS as the wearer's own do, through arkitd: a pinch has to last like somebody's (0.1 s is
sometimes none), and a headset on nobody's head says "not worn", so that visionOS shows nothing: `worn yes` first.
Behind an `adb forward` they are played on the device (tools/panel-play.c): the way there, over Wi-Fi above all, can hold
records up for longer than a pinch lasts, and they come all at once then. Built with the NDK when it is first needed.
The keyboard of type and press stays plugged in until the command ends. The system hides its
software keyboard meanwhile.
tap and swipe work on visionOS too: ikernel makes a look and a pinch of a touch.

Several commands can follow each other: `swipe ... shot after.png` (a shot after an
action waits a moment for the screen to settle). `listen` stands alone: the speaker has
its own socket (`adb forward tcp:27043 tcp:27043`), served once the audio server is up.
"""
import functools
import math
import os
import re
import socket
import struct
import subprocess
import sys
import threading
import time
import zlib

FRAME, POWER, TOUCH, KEY = 0x42464449, 0x57504449, 0x43544449, 0x594B4449
WHEEL = 0x52434449
SENSOR_RATE = 0x52534449
KEYBOARD_LEDS, GAMEPAD_LIGHTS, GAMEPAD_MOTOR = 0x4C4B4449, 0x4C474449, 0x56474449
GAMEPAD_COLOR, GAMEPAD_ENABLE = 0x43474449, 0x45474449
AUDIO = 0x55414449
NATURAL_INPUT, HEAD_POSE, VISION_WORN = 0x494E5849, 0x50485849, 0x57565849
# What an 'IXVW' says (kernel/hostlink.h).
WORN = {"no": 2, "ask": 3, "yes": 4}
KEYBOARD, KEYBOARD_KEY = 0x424B4449, 0x4B4B4449


def recv_exact(s, n):
    buf = bytearray()
    while len(buf) < n:
        chunk = s.recv(min(1 << 20, n - len(buf)))
        if not chunk:
            raise EOFError("panel link closed")
        buf += chunk
    return bytes(buf)


MAX_FRAME_BYTES = 64 << 20


def link_magic(magic):
    """True for a magic as the links' records have them: 'I', then three of A-Z and 0-9."""
    tag = struct.pack("<I", magic)
    return tag[:1] == b"I" and all(65 <= c <= 90 or 48 <= c <= 57 for c in tag[1:])


def read_message(s):
    """Read frames and power, skipping what this viewer does not serve or does not know.

    A record of a newer ikernel's is 16 bytes to pass over: one with bytes after them is sent
    only to a client that asked for it.
    """
    magic, a, b, c = struct.unpack("<4I", recv_exact(s, 16))
    while magic not in (POWER, FRAME) and link_magic(magic):
        magic, a, b, c = struct.unpack("<4I", recv_exact(s, 16))
    if magic == POWER:
        return "power", bool(a)
    if magic != FRAME:
        raise ValueError(f"unexpected panel message magic: {magic:#x}")
    size = a * b * 4
    if a == 0 or b == 0 or size > MAX_FRAME_BYTES:
        raise ValueError(f"invalid panel frame dimensions: {a}x{b}")
    return "frame", (a, b, c, recv_exact(s, size))


class Frames(threading.Thread):
    """Reads every frame the link sends; keeps the newest."""

    def __init__(self, sock):
        super().__init__(daemon=True)
        self.sock, self.cond = sock, threading.Condition()
        self.last, self.count, self.at, self.keep, self.on = None, 0, 0.0, None, None
        self.closed = False
        self.close_reason = None

    def run(self):
        try:
            while True:
                kind, f = read_message(self.sock)
                with self.cond:
                    if kind == "power":
                        self.on = f
                    else:
                        self.last, self.count, self.at = f, self.count + 1, time.time()
                        if self.keep is not None:
                            self.keep.append(f)
                    self.cond.notify_all()
        except EOFError:
            self.close_reason = "panel link closed"
        except (OSError, ValueError) as exc:
            self.close_reason = f"{type(exc).__name__}: {exc}"
        finally:
            with self.cond:
                self.closed = True
                self.cond.notify_all()

    def settled(self, quiet):
        """The newest frame once none has arrived for `quiet` seconds, or after twice that
        if the screen keeps animating."""
        with self.cond:
            while self.last is None and not self.closed:
                self.cond.wait()
            if self.last is None:
                raise EOFError(self.close_reason or "panel link closed")
            end = time.time() + 2 * quiet
            while time.time() - self.at < quiet and time.time() < end:
                self.cond.wait(min(quiet - (time.time() - self.at), end - time.time()) + 0.01)
            return self.last


def write_png(path, w, h, rgba):
    def chunk(tag, data):
        f.write(struct.pack(">I4s", len(data), tag))
        f.write(data)
        f.write(struct.pack(">I", zlib.crc32(data, zlib.crc32(tag))))

    stride = w * 4
    row_size = stride + 1
    # Keep only a small group of filter-0 rows, with the leading bytes left zero.
    block_rows = max(1, min(h, (64 << 10) // row_size))
    block = memoryview(bytearray(block_rows * row_size))
    rgba = memoryview(rgba)
    encoder = zlib.compressobj(level=3)
    with open(path, "wb") as f:
        f.write(b"\x89PNG\r\n\x1a\n")
        chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
        # Contiguous IDAT chunks carry one zlib stream, not one stream per block.
        for y in range(0, h, block_rows):
            count = min(block_rows, h - y)
            for row in range(count):
                start = (y + row) * stride
                end = (row + 1) * row_size
                block[end - stride:end] = rgba[start:start + stride]
            data = encoder.compress(block[:count * row_size])
            if data:
                chunk(b"IDAT", data)
        chunk(b"IDAT", encoder.flush())
        chunk(b"IEND", b"")


def touch(s, phase, x, y, finger=0):
    s.sendall(struct.pack("<3I2f", TOUCH, finger, phase, x, y))


@functools.lru_cache
def vision_view():
    """What the panel shows of visionOS's room, from the one place that says so."""
    path = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../kernel/vision_view.h")
    with open(path, encoding="utf-8") as f:
        return {name: float(value) for name, value in
                re.findall(r"^static const double kVision(\w+) = (-?[\d.]+);", f.read(), re.M)}


def natural_input(x, y, dx=0.0, dy=0.0, pinching=False, ended=False):
    """An 'IXNI' record: the eyes at a point of the panel (0..1), the right hand from
    where it rests by what moves content dx, dy (in panels)."""
    v = vision_view()
    gaze = (2 * x - 1) * v["ViewTanX"], (1 - 2 * y) * v["ViewTanY"], -1.0
    hand = (v["HandX"] - dx * 2 * v["ViewTanX"] * v["ContentZ"],
            v["HandY"] + dy * 2 * v["ViewTanY"] * v["ContentZ"], v["HandZ"])
    # 32: for a head that has not moved; ikernel carries it to where the head is.
    flags = 32 | 1 | (2 if pinching else 0) | (16 if ended else 0)
    return struct.pack("<2I20f", NATURAL_INPUT, flags, 0, 0, 0, *gaze, *hand, 0, 0, 0, 1, *(0.0,) * 7)


def head_pose(yaw, x=0.0, y=0.0, z=0.0):
    """An 'IXHP' record: the head at a point of visionOS's world, turned `yaw` degrees left and
    still. It stays there when the connection ends."""
    half = math.radians(yaw) / 2
    return struct.pack("<2IQ13f", HEAD_POSE, 4, 0, x, y, z, 0, math.sin(half), 0, math.cos(half), *(0.0,) * 6)


# A US keyboard: HID usages of page 7, for a character with and without Shift.
KEYS = {c: (usage, shift)
        for first, plain, shifted in ((0x04, "abcdefghijklmnopqrstuvwxyz", "ABCDEFGHIJKLMNOPQRSTUVWXYZ"),
                                      (0x1E, "1234567890", "!@#$%^&*()"), (0x28, "\n", ""), (0x2B, "\t -=[]\\", "\0\0_+{}|"),
                                      (0x33, ";'`,./", ":\"~<>?"))
        for shift, chars in enumerate((plain, shifted))
        for usage, c in enumerate(chars, first) if c != "\0"}
MODIFIERS = {"ctrl": 0xE0, "shift": 0xE1, "alt": 0xE2, "cmd": 0xE3}
NAMED_KEYS = {"return": 0x28, "esc": 0x29, "backspace": 0x2A, "tab": 0x2B, "space": 0x2C,
              "right": 0x4F, "left": 0x50, "down": 0x51, "up": 0x52,
              "globe": 0x0C << 16 | 0x29D}  # the next input language; on the consumer page


def chord(name):
    """The usages of a key such as `cmd+l`, modifiers first, or None."""
    *modifiers, key = name.split("+")
    usage = NAMED_KEYS.get(key) or KEYS.get(key, (None,))[0]
    if usage is None or not all(m in MODIFIERS for m in modifiers):
        return None
    return [MODIFIERS[m] for m in modifiers] + [usage]


def characters(text):
    """The usages of each character of a text, or None if this keyboard lacks one."""
    if not text or not all(c in KEYS for c in text):
        return None
    return [([MODIFIERS["shift"]] if shift else []) + [usage] for usage, shift in (KEYS[c] for c in text)]


def keyboard_device():
    """An 'IDKB' record: a USB keyboard in the last slot, with the Globe key, every modifier and Caps Lock.
    The link unplugs it when the connection ends."""
    flags = 1 | 2 | 8 | 0xFF << 8 | 1 << 16
    return struct.pack("<5I40s128s", KEYBOARD, 7, 0, 0, flags,
                       b"50697369-6f6e-4b65-7973-000000000007", b"panel.py keyboard")


def key_records(usages):
    """The 'IDKK' records of a chord: down in order, up in the reverse order."""
    return [struct.pack("<5I", KEYBOARD_KEY, 7, usage >> 16 or 0x07, usage & 0xFFFF, down)
            for down, order in ((1, usages), (0, usages[::-1])) for usage in order]


class Hands:
    """What the eyes and the right hand do: each record with its time (s), in one go, as a headset reports them."""

    def __init__(self):
        self.records, self.end = [], 0.0

    def rest(self, seconds, *state, **options):
        """The same state again and again for a while."""
        steps = max(1, math.ceil(seconds * 30))
        self.records += [(self.end + seconds * k / steps, natural_input(*state, **options)) for k in range(steps)]
        self.end += seconds

    def look(self, x, y, seconds):
        self.rest(seconds, x, y)

    def pinch(self, x, y, seconds=0.3):
        self.rest(0.5, x, y)
        self.rest(seconds, x, y, pinching=True)
        self.rest(0.15, x, y)

    def drag(self, x1, y1, x2, y2, seconds=0.5):
        self.rest(0.5, x1, y1)
        self.rest(0.1, x1, y1, pinching=True)
        steps = max(2, int(seconds * 60))
        for k in range(1, steps + 1):
            self.end += seconds / steps
            self.records.append((self.end, natural_input(x1, y1, (x2 - x1) * k / steps, (y2 - y1) * k / steps, pinching=True)))
        self.rest(0.15, x1, y1, x2 - x1, y2 - y1)

    def sleep(self, seconds):
        self.end += seconds

    def play(self, device, send=None):
        """On the `device` behind the port (behind()), or, where there is none, from here by `send`. NotPlayed if it went wrong."""
        if device:
            return play_there(self, *device)
        begun = time.monotonic()
        for at, record in self.records + [(self.end, b"")]:
            time.sleep(max(0, begun + at - time.monotonic()))
            if record:
                send(record)


class NotPlayed(Exception):
    """The device did not play the eyes and the hand, or not in time."""


def adb(*words, given=None, timeout=60):
    try:
        r = subprocess.run(["adb", *words], input=given, capture_output=True, timeout=timeout)
    except subprocess.TimeoutExpired:
        raise NotPlayed("adb does not answer")
    if r.returncode:
        raise NotPlayed((r.stderr or r.stdout).decode(errors="replace").strip() or f"adb: {r.returncode}")
    return r.stdout.decode(errors="replace")


def behind(port):
    """The device a port of this computer leads to by `adb forward`, as (serial, port there). None: ikernel is no device's."""
    try:
        forwards = [line.split() for line in adb("forward", "--list").splitlines()]
    except FileNotFoundError:  # no adb: a container, or a Mac without one
        return None
    for serial, here, there in (f for f in forwards if len(f) == 3):
        if here == f"tcp:{port}" and there.startswith("tcp:"):
            return serial, int(there[4:])


def player():
    """tools/panel-play.c for the device, built if there is none or an older one."""
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
    source, program = os.path.join(root, "tools/panel-play.c"), os.path.join(root, "build/android/panel-play")
    if not os.path.exists(program) or os.path.getmtime(program) < os.path.getmtime(source):
        r = subprocess.run([os.path.join(root, "scripts/build-player.sh")], capture_output=True, text=True)
        if r.returncode:
            raise NotPlayed(f"scripts/build-player.sh: {r.stderr.strip()}")
    return program


def play_there(hands, serial, port):
    """Plays them on the device and waits until ikernel has them all: the shell may use the link's TCP port, as `adb forward` does."""
    there = f"/data/local/tmp/panel-play.{os.getpid()}"
    lines = "".join(f"{at * 1000:.1f} {record.hex()}\n" for at, record in hands.records) + f"{hands.end * 1000:.1f}\n"
    adb("-s", serial, "push", player(), there)
    return adb("-s", serial, "shell", f"chmod 755 {there}; {there} {port}; r=$?; rm -f {there}; exit $r",
               given=lines.encode(), timeout=hands.end + 30).strip()


def panel_port():
    """The panel port, or a message saying which setting cannot be one."""
    value = os.environ.get("IDROID_PANEL_PORT", "27042")
    try:
        port = int(value)
    except ValueError:
        sys.exit(f"IDROID_PANEL_PORT={value!r}: not a port number")
    if not 1 <= port <= 65535:
        sys.exit(f"IDROID_PANEL_PORT={value}: not a port number")
    return port


def argument(argv, i):
    """The argument the command at `i` needs, or the usage text."""
    if i + 1 >= len(argv):
        sys.exit(__doc__)
    return argv[i + 1]


def directory(path):
    """The directory the command writes into, or a message saying it is not one."""
    if not os.path.isdir(path):
        sys.exit(f"{path}: not a directory")
    return path


def numbers(argv, i, count):
    """The `count` numbers the command at `i` needs, or the usage text."""
    if i + count >= len(argv):
        sys.exit(__doc__)
    try:
        return [float(v) for v in argv[i + 1:i + 1 + count]]
    except ValueError:
        sys.exit(__doc__)


def positions(argv, i, count):
    """The `count` positions across the panel the command at `i` needs, or the usage text."""
    values = numbers(argv, i, count)
    if not all(math.isfinite(v) and 0 <= v <= 1 for v in values):
        sys.exit(__doc__)
    return values


def _optional_duration(argv, i, default):
    """A positive duration at `i` if that token looks like a number, else `default`."""
    # A duration if this looks like a number, so a bad one is refused before the
    # gesture is sent; otherwise it is the next command.
    if i < len(argv) and argv[i] and all(c in "+-0123456789." for c in argv[i]):
        dur = numbers(argv, i - 1, 1)[0]
        if not math.isfinite(dur) or dur <= 0:
            sys.exit(__doc__)
        return dur, i + 1
    return default, i


def listen(path, seconds):
    """Writes what the speaker plays in the next `seconds` to a WAV file (silence where
    nothing plays, as the link sends samples only while there is sound)."""
    s = socket.create_connection(("127.0.0.1", panel_port() + 1))
    try:
        _listen(s, path, seconds)
    finally:
        _close_socket(s)


def _listen(s, path, seconds):
    import wave

    magic, rate, channels, bits = struct.unpack("<4I", recv_exact(s, 16))
    if magic != AUDIO or bits not in (16, 32) or rate == 0 or channels == 0:
        sys.exit("not the audio link")
    frame = channels * bits // 8
    total = int(seconds * rate) * frame
    start = time.monotonic()
    deadline = start + seconds
    out = bytearray()
    pending = b""
    heard = 0
    last = None  # when samples last arrived
    while len(out) < total:
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            break
        s.settimeout(remaining)
        try:
            chunk = s.recv(1 << 16)
        except socket.timeout:
            break
        now = time.monotonic()
        if not chunk or now >= deadline:
            break
        elapsed = now - start
        # Sound after a pause starts where the clock says; sound that goes on follows
        # what came before it, however unevenly it arrives.
        if last is None or elapsed - last > 0.3:
            gap = min(total, int(elapsed * rate) * frame) - len(out)
            if gap > 0:
                out += bytes(gap)
        last = elapsed
        pending += chunk
        whole = min(len(pending) - len(pending) % frame, total - len(out))
        out += pending[:whole]
        heard += whole
        pending = pending[whole:]
    out += bytes(max(0, total - len(out)))
    if bits == 32:
        # IDAU32 is IEEE float. Keep listen's WAV output signed PCM16 for test-audio.sh.
        # A non-finite sample (NaN, infinity) is written as silence.
        import array
        pcm = array.array("h", (min(32767, max(-32768, round(x * 32768))) if math.isfinite(x) else 0
                                for x, in struct.iter_unpack("<f", out)))
        if sys.byteorder != "little":
            pcm.byteswap()
        out = pcm.tobytes()
    with wave.open(path, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(bytes(out))
    heard_as = "Float32 input, PCM16 WAV" if bits == 32 else "PCM16"
    print(f"{path}: {rate} Hz, {channels} channels, {heard_as}; {heard // frame / rate:.2f} s of sound in {seconds:g} s")


def parse(argv):
    """The actions the command line asks for, or the usage text.

    Everything that can be wrong with the arguments is found here, before the panel link is
    opened, so a bad command line says what is wrong instead of failing to connect.
    """
    actions = []
    i = 0
    while i < len(argv):
        cmd = argv[i]
        if cmd == "shot":
            actions.append(("shot", argument(argv, i)))
            i += 2
        elif cmd == "tap":
            x, y = positions(argv, i, 2)
            actions.append(("tap", x, y))
            i += 3
        elif cmd == "hold":
            x, y = positions(argv, i, 2)
            dur, i = _optional_duration(argv, i + 3, 0.6)
            actions.append(("hold", x, y, dur))
        elif cmd == "swipe":
            x1, y1, x2, y2 = positions(argv, i, 4)
            dur, i = _optional_duration(argv, i + 5, 0.3)
            actions.append(("swipe", x1, y1, x2, y2, dur))
        elif cmd in ("look", "pinch", "drag"):
            where = positions(argv, i, 4 if cmd == "drag" else 2)
            i += 1 + len(where)
            dur = {"look": 1.0, "pinch": 0.3, "drag": 0.5}[cmd]
            if i < len(argv) and argv[i] and all(c in "+-0123456789." for c in argv[i]):
                dur = numbers(argv, i - 1, 1)[0]
                if not math.isfinite(dur) or dur <= 0:
                    sys.exit(__doc__)
                i += 1
            actions.append((cmd, *where, dur))
        elif cmd == "head":
            count = 1
            while count < 4 and i + 1 + count < len(argv) and re.fullmatch(r"-?[\d.]+", argv[i + 1 + count]):
                count += 1
            if count not in (1, 4):
                sys.exit(__doc__)
            actions.append(("head", numbers(argv, i, count)))
            i += 1 + count
        elif cmd == "worn":
            word = WORN.get(argument(argv, i))
            if word is None:
                sys.exit(__doc__)
            actions.append(("worn", word))
            i += 2
        elif cmd == "wake":
            actions.append(("wake",))
            i += 1
        elif cmd == "key":
            name, _, held = argument(argv, i).partition(":")
            if name not in ("power", "volup", "voldown", "home"):
                sys.exit(__doc__)
            if held:
                try:
                    held = float(held)
                except ValueError:
                    sys.exit(__doc__)
                if not math.isfinite(held) or held <= 0:
                    sys.exit(__doc__)
            actions.append(("key", name, held) if held else ("key", name))
            i += 2
        elif cmd in ("type", "press"):
            text = argument(argv, i)
            chords = characters(text.replace("\\n", "\n")) if cmd == "type" else [chord(text)]
            if not chords or None in chords:
                sys.exit(f"{text!r}: not on a US keyboard")
            actions.append(("keys", chords))
            i += 2
        elif cmd == "crown":
            total, = numbers(argv, i, 1)
            actions.append(("crown", total))
            i += 2
        elif cmd == "watch":
            out = argument(argv, i)
            i += 2
            dur = 10.0
            if i < len(argv) and argv[i].replace(".", "").isdigit():
                try:
                    dur = float(argv[i])
                except ValueError:
                    sys.exit(__doc__)
                i += 1
            actions.append(("watch", directory(out), dur))
        elif cmd == "rec":
            actions.append(("rec",))
            i += 1
        elif cmd == "save":
            out = argument(argv, i)
            i += 2
            every = 1
            if i < len(argv) and argv[i].isdigit():
                every = int(argv[i])
                if every == 0:
                    sys.exit(__doc__)
                i += 1
            actions.append(("save", directory(out), every))
        elif cmd == "sleep":
            seconds = numbers(argv, i, 1)[0]
            if not math.isfinite(seconds) or seconds < 0:
                sys.exit(__doc__)
            actions.append(("sleep", seconds))
            i += 2
        else:
            sys.exit(__doc__)
    return actions


def main(argv):
    if argv[:1] == ["listen"]:
        if len(argv) not in (2, 3):
            sys.exit(__doc__)
        seconds = numbers(argv, 1, 1)[0] if len(argv) == 3 else 5
        if not math.isfinite(seconds) or seconds <= 0:
            sys.exit(__doc__)
        listen(argv[1], seconds)
        return
    actions, port = gathered(parse(argv)), panel_port()
    s = None
    try:
        device = behind(port) if any(a[0] == "hands" for a in actions) else None
        if not device or any(a[0] != "hands" for a in actions):  # else no pictures over adb for nothing
            s = socket.create_connection(("127.0.0.1", port))
        _run_panel(s, actions, device)
    except NotPlayed as e:
        sys.exit(f"the look or pinch does not count: {e}")
    finally:
        if s:
            _close_socket(s)


def gathered(actions):
    """Looks, pinches and drags that follow each other, and the pauses after them, as one ("hands", Hands)."""
    out = []
    for action in actions:
        if action[0] in ("look", "pinch", "drag") and (not out or out[-1][0] != "hands"):
            out.append(("hands", Hands()))
        if action[0] in ("look", "pinch", "drag", "sleep") and out and out[-1][0] == "hands":
            getattr(out[-1][1], action[0])(*action[1:])
        else:
            out.append(action)
    return out


def _close_socket(s):
    try:
        s.shutdown(socket.SHUT_RDWR)
    except OSError:
        pass
    s.close()


def _run_panel(s, actions, device):
    if s:
        s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        frames = Frames(s)
        frames.start()
    acted = plugged = False
    for action in actions:
        cmd = action[0]
        if cmd == "shot":
            path = action[1]
            try:
                w, h, seq, px = frames.settled(1.5 if acted else 0.3)
            except EOFError as e:
                sys.exit(e)
            write_png(path, w, h, px)
            print(f"{path}: frame {seq}, {w}x{h} ({frames.count} received), panel {'on' if frames.on else 'off'}")
        elif cmd == "tap":
            _, x, y = action
            touch(s, 0, x, y)
            time.sleep(0.08)
            touch(s, 2, x, y)
            acted = True
        elif cmd == "hold":
            _, x, y, seconds = action
            touch(s, 0, x, y)
            time.sleep(seconds)
            touch(s, 2, x, y)
            acted = True
        elif cmd == "swipe":
            _, x1, y1, x2, y2, seconds = action
            steps = max(2, int(seconds / 0.016))
            touch(s, 0, x1, y1)
            for k in range(1, steps + 1):
                time.sleep(seconds / steps)
                touch(s, 1, x1 + (x2 - x1) * k / steps, y1 + (y2 - y1) * k / steps)
            touch(s, 2, x2, y2)
            acted = True
        elif cmd == "hands":
            said = action[1].play(device, s and s.sendall)
            if said:
                print(said)
            acted = True
        elif cmd == "head":
            s.sendall(head_pose(*action[1]))
            acted = True
        elif cmd == "worn":
            s.sendall(struct.pack("<5I", VISION_WORN, action[1], 0, 0, 0))
        elif cmd == "wake":  # the side button, if the panel is off
            with frames.cond:
                while frames.on is None and not frames.closed:
                    frames.cond.wait()
                on = frames.on
            if on is None:
                sys.exit("panel link closed")
            if not on:
                for down in (1, 0):
                    s.sendall(struct.pack("<5I", KEY, 0x0C, 0x30, down, 0))
                    time.sleep(0.08)
                with frames.cond:
                    frames.cond.wait_for(lambda: frames.on, 5)
                    on = frames.on
                if not on:
                    sys.exit("the panel is still off: the side button did not wake it")
            acted = True
        elif cmd == "key":
            name = action[1]
            held = action[2] if len(action) > 2 else 0.08
            usage = {"power": 0x30, "volup": 0xE9, "voldown": 0xEA, "home": 0x40}[name]
            s.sendall(struct.pack("<5I", KEY, 0x0C, usage, 1, 0))
            time.sleep(held)
            s.sendall(struct.pack("<5I", KEY, 0x0C, usage, 0, 0))
            acted = True
        elif cmd == "keys":  # type and press
            if not plugged:
                s.sendall(keyboard_device())
                time.sleep(2)  # for the system to open it and the app to take its text from it
                plugged = True
            for usages in action[1]:
                for record in key_records(usages):
                    s.sendall(record)
                    time.sleep(0.03)
                time.sleep(0.1)
            acted = True
        elif cmd == "crown":  # a Digital Crown, turned: so far in all, in small steps
            total = action[1]
            steps = 20
            for _ in range(steps):
                s.sendall(struct.pack("<If3I", WHEEL, total / steps, 0, 1, 0))
                time.sleep(0.02)
            acted = True
        elif cmd == "watch":
            out, seconds = action[1], action[2]
            with frames.cond:
                frames.keep = []
            time.sleep(seconds)
            with frames.cond:
                kept, frames.keep = frames.keep, None
            for w, h, seq, px in kept:
                write_png(f"{out}/frame-{seq:05d}.png", w, h, px)
            print(f"{out}: {len(kept)} frames")
        elif cmd == "rec":  # keep the frames from here on, for `save`
            with frames.cond:
                frames.keep = []
        elif cmd == "save":  # save DIR [every]: every Nth frame kept since `rec`
            out, every = action[1], action[2]
            with frames.cond:
                kept, frames.keep = frames.keep or [], None
            for w, h, seq, px in kept[::every]:
                write_png(f"{out}/frame-{seq:05d}.png", w, h, px)
            print(f"{out}: {len(kept)} frames, {len(kept[::every])} saved")
        elif cmd == "sleep":
            seconds = action[1]
            time.sleep(seconds)
        else:
            sys.exit(__doc__)
    time.sleep(0.05)


if __name__ == "__main__":
    main(sys.argv[1:])
