#!/usr/bin/env python3
# Gridline - K-475: the crash pop-up is used right after it slept (it draws only when something happens). A real window on the
# tests' own display, real pointer and key events (XTest), scratch config and HOME; what a button starts is caught by a script
# (APPIMAGE is what Gridline restarts from). Each time after 1.5 s of quiet:
#   * by mouse: a button shows the pointer and the press within LIMIT ms, and does its job; a fast click is not lost;
#   * by key: Tab reaches the buttons, Space and Enter press, Esc closes and starts nothing;
#   * the window made larger, or covered and uncovered while it sleeps, is drawn again;
#   * for a frozen program: Keep waiting by mouse and Esc, and the pop-up goes when the program comes back;
#   * asked to close, it closes.
#   python3 k475_crash_window_use_app.py <gridline-app> <out dir>
import ctypes
import glob
import mmap
import os
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time

APP, OUT = sys.argv[1:3]
if not sys.platform.startswith("linux") or not os.environ.get("DISPLAY"):
    print("ok - skipped: needs an X display")
    sys.exit(0)
try:
    X, T = ctypes.CDLL("libX11.so.6"), ctypes.CDLL("libXtst.so.6")
except OSError as e:
    print("ok - skipped: %s" % e)
    sys.exit(0)
LIMIT = 50 * float(os.environ.get("GRIDLINE_K475_LATENCY_SCALE", "3"))  # ms: about 50 on a free machine with a software renderer
QUIET = 1.5
UL = ctypes.c_ulong
X.XOpenDisplay.restype = ctypes.c_void_p
D = ctypes.c_void_p(X.XOpenDisplay(None))
X.XDefaultRootWindow.restype = UL
X.XCreateSimpleWindow.restype = UL
X.XGetImage.restype = ctypes.c_void_p
ROOT = X.XDefaultRootWindow(D)
failures = 0


def ok(cond, what):
    global failures
    failures += not cond
    print(("ok - " if cond else "FAIL: ") + what, flush=True)


def move(x, y):
    T.XTestFakeMotionEvent(D, -1, int(x), int(y), UL(0))
    X.XSync(D, 0)


def button(down):
    T.XTestFakeButtonEvent(D, 1, int(down), UL(0))
    X.XSync(D, 0)


def key(sym):
    k = X.XKeysymToKeycode(D, UL(sym))
    T.XTestFakeKeyEvent(D, k, 1, UL(0))
    T.XTestFakeKeyEvent(D, k, 0, UL(0))
    X.XSync(D, 0)


TAB, ENTER, ESC, SPACE = 0xFF09, 0xFF0D, 0xFF1B, 0x20


def mapped():
    """The windows on the screen: [(id, x, y, w, h)]."""
    a, b, kids, n = UL(), UL(), ctypes.POINTER(UL)(), ctypes.c_uint()
    X.XQueryTree(D, UL(ROOT), ctypes.byref(a), ctypes.byref(b), ctypes.byref(kids), ctypes.byref(n))
    out = []
    for i in range(n.value):
        x, y, w, h, c, d = ctypes.c_int(), ctypes.c_int(), ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint()
        X.XGetGeometry(D, UL(kids[i]), ctypes.byref(a), ctypes.byref(x), ctypes.byref(y), ctypes.byref(w), ctypes.byref(h), ctypes.byref(c), ctypes.byref(d))
        attr = (ctypes.c_char * 256)()  # XWindowAttributes; map_state is asked for through its offset (LP64: 92)
        X.XGetWindowAttributes(D, UL(kids[i]), attr)
        if struct.unpack_from("i", attr, 92)[0] == 2:
            out.append((kids[i], x.value, y.value, w.value, h.value))
    return out


def window(before):
    """The pop-up's own: the largest of those that were not there before it."""
    return max((w for w in mapped() if w not in before), key=lambda w: w[3] * w[4], default=None)


def pixels(win):
    """A few rows out of the picture on the screen, as bytes."""
    image = X.XGetImage(D, UL(ROOT), win[1] + 20, win[2] + 20, win[3] - 40, win[4] - 40, UL(0xFFFFFF), 2)
    data = ctypes.cast(image + 16, ctypes.POINTER(ctypes.c_void_p))[0]  # XImage.data
    stride = ctypes.cast(image + 44, ctypes.POINTER(ctypes.c_int))[0]  # XImage.bytes_per_line
    out = ctypes.string_at(data, stride * (win[4] - 40))
    X.XDestroyImage(ctypes.c_void_p(image))
    return out


REPORT = """GRIDLINE CRASH CODE 1
id: GL-5011AB0C
kind: %s
cause: SIGSEGV (11) code 1 address 0x8
thread: ui
time: 2026-12-08T07:00:00Z
uptime: 12 s
version: 0.8.0
build: test
arch: x86_64
os: test
gpu: test
unsaved work: no
stack:
  0 gridline-app +0x1000
END GRIDLINE CRASH CODE
"""


class Popup:
    def __init__(self, tag, kind="crash", session=None):
        self.dir = os.path.join(OUT, tag)
        reports = self.dir + "/gridline/crash-reports"
        os.makedirs(reports)
        self.report = reports + "/%s-20261208-070000-1.txt" % kind
        with open(self.report, "w") as f:
            f.write(REPORT % kind)
        self.started = self.dir + "/started"
        stub = self.dir + "/stub.sh"
        with open(stub, "w") as f:
            f.write('#!/bin/sh\necho "start $*" >> "%s"\n' % self.started)
        os.chmod(stub, 0o755)
        env = dict(os.environ, GRIDLINE_CONFIG_HOME=self.dir, HOME=self.dir, APPIMAGE=stub, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
                   GRIDLINE_NO_NETWORK="1", GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CRASH_DIALOG_REPORT="1")
        move(2, 2)
        before = self.before = mapped()
        self.lines, self.buttons = [], {}
        self.p = subprocess.Popen([APP, "--crash-dialog", self.report] + (["--crash-session", session] if session else []), env=env,
                                  stdout=subprocess.DEVNULL, stderr=subprocess.PIPE, text=True)
        threading.Thread(target=self.read, daemon=True).start()
        t = time.monotonic()
        while time.monotonic() - t < 60 and not self.buttons:
            time.sleep(0.05)
        time.sleep(1)
        self.win = window(before)
        X.XSetInputFocus(D, UL(self.win[0]), 1, UL(0))
        X.XSync(D, 0)
        time.sleep(QUIET)

    def read(self):
        for s in self.p.stderr:
            v = s.split()
            if v and v[0] == "CRASHDIALOG":
                self.buttons[int(v[1])] = ([float(q) for q in v[2:6]], v[6] if len(v) > 6 else "")
                self.lines.append((time.monotonic(), int(v[1]), v[6] if len(v) > 6 else ""))

    def at(self, i):
        (a, b, c, d), _ = self.buttons[i]
        return self.win[1] + (a + c) / 2, self.win[2] + (b + d) / 2

    def until(self, f, limit=3.0):
        """ms until f() holds (None: never)."""
        t = time.monotonic()
        while time.monotonic() - t < limit:
            if f():
                return (time.monotonic() - t) * 1000
            time.sleep(0.001)
        return None

    def ends(self):
        try:
            return self.p.wait(5)
        except subprocess.TimeoutExpired:
            return None

    def started_with(self):
        time.sleep(0.3)
        return open(self.started).read().strip() if os.path.exists(self.started) else ""

    def kill(self):
        if self.p.poll() is None:
            self.p.kill()
        self.p.wait()


def fast(ms):
    return ms is not None and ms <= LIMIT


def show(ms):
    return "never" if ms is None else "%.0f ms" % ms


shutil.rmtree(OUT, ignore_errors=True)
JOBS = {0: ("Restart", "start"), 1: ("Restart in safe mode", "start --safe-mode"), 2: ("Close", "")}

for i, (name, job) in JOBS.items():
    w = Popup("mouse%d" % i)
    try:
        move(*w.at(i))
        a = w.until(lambda: "h" in w.buttons[i][1])
        time.sleep(QUIET)
        button(True)
        b = w.until(lambda: "p" in w.buttons[i][1])
        time.sleep(QUIET)
        button(False)
        ok(fast(a) and fast(b), "%s by mouse: the pointer shows after %s, the press after %s (at most %.0f)" % (name, show(a), show(b), LIMIT))
        ok(w.ends() == 0 and w.started_with() == job, "%s by mouse does its job (%s)" % (name, w.started_with()))
    finally:
        w.kill()
    w = Popup("fast%d" % i)
    try:
        move(*w.at(i))
        button(True)
        button(False)
        ok(w.ends() == 0 and w.started_with() == job, "%s: one fast click out of the quiet is enough (%s)" % (name, w.started_with()))
    finally:
        w.kill()
    w = Popup("key%d" % i)
    try:
        times = []
        for _ in range(8):
            before = len(w.lines)
            key(TAB)
            times.append(w.until(lambda: len(w.lines) > before, 0.5))
            if "f" in w.buttons[i][1]:
                break
        ok("f" in w.buttons[i][1] and fast(times[-1]), "%s: Tab reaches it (%d times, shown after %s)" % (name, len(times), show(times[-1])))
        time.sleep(QUIET)
        key(ENTER if i else SPACE)
        ok(w.ends() == 0 and w.started_with() == job, "%s by key does its job (%s)" % (name, w.started_with()))
    finally:
        w.kill()

w = Popup("esc")
try:
    key(ESC)
    ok(w.ends() == 0 and w.started_with() == "", "Esc closes it and starts nothing (%s)" % w.started_with())
finally:
    w.kill()

w = Popup("window")
try:
    was = pixels(w.win)
    ok(len(set(was)) > 8, "the pop-up is on the screen")
    cover = X.XCreateSimpleWindow(D, UL(ROOT), w.win[1] - 10, w.win[2] - 10, w.win[3] + 20, w.win[4] + 20, 0, UL(0), UL(0xFF00FF))
    X.XMapRaised(D, UL(cover))
    X.XSync(D, 0)
    time.sleep(QUIET)
    ok(pixels(w.win) != was, "another window covers it")
    X.XDestroyWindow(D, UL(cover))
    X.XSync(D, 0)
    ms = w.until(lambda: pixels(w.win) == was)
    ok(ms is not None and ms < 1000, "uncovered while it sleeps it is whole again (%s)" % show(ms))
    time.sleep(QUIET)
    old = w.buttons[2][0]
    X.XResizeWindow(D, UL(w.win[0]), w.win[3] + 120, w.win[4] + 90)
    X.XSync(D, 0)
    ms = w.until(lambda: w.buttons[2][0] != old)
    ok(ms is not None and ms < 1000, "made larger while it sleeps it is laid out anew (%s)" % show(ms))
    time.sleep(QUIET)
    w.win = window(w.before)
    move(*w.at(2))
    button(True)
    button(False)
    ok(w.ends() == 0 and w.started_with() == "", "and its Close is where it shows")
finally:
    w.kill()

w = Popup("ask")
try:
    t = time.monotonic()
    w.p.send_signal(signal.SIGTERM)
    ok(w.ends() == 0, "asked to close it closes (%.1f s)" % (time.monotonic() - t))
finally:
    w.kill()

# A frozen program: a real session's block, with a process of the test's own as the program.
home = os.path.join(OUT, "session")
os.makedirs(home)
app = subprocess.Popen([APP, "--hidden", "--no-update-check"], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                       env=dict(os.environ, GRIDLINE_CONFIG_HOME=home, HOME=home, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_NO_NETWORK="1",
                                GRIDLINE_NO_SCREEN_READER="1"))
block = b""
t = time.monotonic()
while time.monotonic() - t < 60 and not (len(block) > 128 and block[:4] == b"GLS1"):
    time.sleep(0.2)
    for f in glob.glob(home + "/gridline/crash-reports/session-*.bin"):
        block = open(f, "rb").read()
app.terminate()
try:
    app.wait(30)
except subprocess.TimeoutExpired:
    app.kill()
    app.wait()
ok(block[:4] == b"GLS1", "a session's block to work with")
FROZEN, SNOOZE = 40, 44  # core/CrashInternal.h, SessionBlock
for tag in ("back", "waitmouse", "waitesc") if block[:4] == b"GLS1" else ():
    program = subprocess.Popen(["sleep", "300"])
    try:
        path = os.path.join(OUT, "block_" + tag)
        b = bytearray(block)
        struct.pack_into("q", b, 8, program.pid)
        struct.pack_into("II", b, FROZEN, 1, 0)
        with open(path, "wb") as f:
            f.write(b)
        w = Popup(tag, "freeze", path)
        try:
            with open(path, "r+b") as f:
                m = mmap.mmap(f.fileno(), 0)
            ok(w.p.poll() is None and sorted(w.buttons) == [0, 1], "a frozen program: Keep waiting and Force restart (%s)" % sorted(w.buttons))
            if tag == "back":
                t = time.monotonic()
                struct.pack_into("I", m, FROZEN, 0)
                ok(w.ends() == 0, "the program comes back: the pop-up goes (%.1f s)" % (time.monotonic() - t))
            else:
                if tag == "waitesc":
                    key(ESC)
                else:
                    move(*w.at(0))
                    button(True)
                    button(False)
                ok(w.ends() == 0 and struct.unpack_from("I", m, SNOOZE)[0] == 1 and program.poll() is None and w.started_with() == "",
                   "%s: Keep waiting, the program goes on" % ("Esc" if tag == "waitesc" else "a click"))
        finally:
            w.kill()
    finally:
        program.kill()
        program.wait()

print("%d failure(s)" % failures)
sys.exit(1 if failures else 0)
