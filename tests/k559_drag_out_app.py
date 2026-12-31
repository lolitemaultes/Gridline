#!/usr/bin/env python3
# Gridline - K-559: a browser file dragged out of the real app with a real pointer (XTEST), on an X server of the test's own
# (never the user's screen; no window manager), into windows that answer as plugins and other programs do:
#   1. beside Gridline: it gets the file, once; the project is as it was;
#   2. over that window, back into Gridline and let go on the channel rack: Gridline's own drop, the other gets none;
#   3. a window docked inside Gridline's main window (as a plugin's own interface): it gets the file, Gridline nothing;
#   4. one that refuses, and one that never answers: no drop anywhere, Gridline goes on;
#   5. Escape over it with the button held: the drag is over, letting go does nothing.
#   6. an audio clip that plays one second of its file, moved out of the playlist: the window gets a WAV of that second from
#      the project's Rendered folder and the clip stays where it was; Escape, and coming back, leave no file behind.
#   7. an installed plugin's interface docked in Gridline (the CLAP test effect), its view inside Gridline's container window:
#      it gets the file, also when the pointer comes in slantwise, behind the drag label's cut-out; no hole stays in it;
#   8. the audio editor's drag handle (Scribe's gives the same "GL_FILE" drag): the window gets the edited file.
#   9. (--system) with the system taking the pointer from Gridline over a target, as Windows and macOS do (a stand-in, DragOutX11.cpp):
#      after a drop outside the first click in Gridline works; let go on the rack right after coming back, or while the
#      system still has the pointer, there is one new channel, and the next click works too.
#   python3 k559_drag_out_app.py <gridline-app> <gridline_tests_k559_x11> <song> <out dir> [<CLAP test plugin> | --system]
import ctypes
import json
import os
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

APP, HELPER, SONG, OUT = sys.argv[1:5]
SYSTEM = "--system" in sys.argv  # part 9 alone (a test of its own)
CLAP = sys.argv[5] if len(sys.argv) > 5 and not SYSTEM else ""


class Done(Exception):
    pass


failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg, flush=True)
    else:
        failures.append(msg)
        print("FAIL: " + msg, flush=True)
    return cond


try:
    X = ctypes.CDLL("libX11.so.6")
    T = ctypes.CDLL("libXtst.so.6")
except OSError as e:
    print("skipped: %s" % e)
    sys.exit(77)
if not shutil.which("Xvfb"):
    print("skipped: no Xvfb")
    sys.exit(77)
shutil.rmtree(OUT, ignore_errors=True)
MEDIA = os.path.join(OUT, "my sounds")
os.makedirs(MEDIA)


def wav(name, n):
    p = os.path.join(MEDIA, name)
    with open(p, "wb") as f:
        f.write(b"RIFF" + struct.pack("<I", 36 + n * 4) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, 2, 44100, 176400, 4, 16) + b"data" + struct.pack("<I", n * 4))
        f.write(b"".join(struct.pack("<hh", (i * 300) % 20000 - 10000, (i * 300) % 20000 - 10000) for i in range(n)))
    return p


KICK = wav("kick \u00fc 1.wav", 22050)
LOOP = wav("loop.wav", 88200)
URI = "file://" + "".join(c if c.isalnum() and c.isascii() or c in "/-_.~" else "".join("%%%02X" % b for b in c.encode()) for c in KICK)

r, w = os.pipe()
xvfb = subprocess.Popen(["Xvfb", "-displayfd", str(w), "-screen", "0", "2560x1440x24", "-nolisten", "tcp"], pass_fds=(w,), stderr=subprocess.DEVNULL)
os.close(w)
num = b""
while not num.endswith(b"\n"):
    c = os.read(r, 1)
    if not c:
        break
    num += c
DISPLAY = ":" + num.decode().strip()
X.XOpenDisplay.restype = ctypes.c_void_p
D = ctypes.c_void_p(X.XOpenDisplay(DISPLAY.encode()))
X.XDefaultRootWindow.restype = ctypes.c_ulong
ROOT = X.XDefaultRootWindow(D)


def point(x, y):
    T.XTestFakeMotionEvent(D, -1, int(x), int(y), 0)
    X.XFlush(D)


def button(down):
    T.XTestFakeButtonEvent(D, 1, 1 if down else 0, 0)
    X.XFlush(D)


def key(sym):
    k = X.XKeysymToKeycode(D, ctypes.c_ulong(sym))
    T.XTestFakeKeyEvent(D, k, 1, 0)
    T.XTestFakeKeyEvent(D, k, 0, 0)
    X.XFlush(D)


def main_window():
    """The largest mapped window under the root, and its place."""
    a, b, kids, cnt = ctypes.c_ulong(), ctypes.c_ulong(), ctypes.POINTER(ctypes.c_ulong)(), ctypes.c_uint()
    X.XQueryTree(D, ctypes.c_ulong(ROOT), ctypes.byref(a), ctypes.byref(b), ctypes.byref(kids), ctypes.byref(cnt))
    best = (0, 0, 0, 0)
    for i in range(cnt.value):
        x, y, gw, gh, bw, dep = ctypes.c_int(), ctypes.c_int(), ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint(), ctypes.c_uint()
        X.XGetGeometry(D, ctypes.c_ulong(kids[i]), ctypes.byref(a), ctypes.byref(x), ctypes.byref(y), ctypes.byref(gw), ctypes.byref(gh), ctypes.byref(bw), ctypes.byref(dep))
        if gw.value * gh.value > best[0]:
            best = (gw.value * gh.value, kids[i], x.value, y.value)
    return best[1:]


class Reader:
    """A running program and its output, line by line."""

    def __init__(self, args, env):
        self.p = subprocess.Popen(args, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        self.lines = []
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for s in self.p.stdout:
            self.lines.append(s)

    def wait(self, f, limit=8.0):
        t = time.time()
        while not f() and time.time() - t < limit:
            time.sleep(0.01)
        return f()

    def last(self, pat):
        for s in reversed(self.lines):
            m = re.search(pat, s)
            if m:
                return m
        return None


# The project: the test song with an audio clip on track 4 that starts half a second into its file and plays one second.
song = json.load(open(SONG))
song["channels"].append({"id": 401, "name": "Loop", "color": 5219296, "gain": 0.78, "pan": 0, "pitch": 0, "muted": False, "mixerTrack": 0,
                         "plugin": {"type": "gl.sampler", "data": LOOP, "params": []}})
ppq = int(song.get("ppq", 96))
TICKS = round(float(song.get("tempo", 120)) / 60 * ppq)  # a second, in whole ticks
song["playlist"].append({"id": 403, "kind": "audio", "source": 401, "track": 3, "start": ppq * 36, "length": TICKS,
                         "audioStart": 0.5})
song["nextId"] = max(int(song.get("nextId", 100)), 400) + 10
SONG = os.path.join(OUT, "song.gridline.json")
json.dump(song, open(SONG, "w"))
RENDERED = os.path.join(OUT, "Rendered")

LAST = 20000
env = dict(os.environ, DISPLAY=DISPLAY, SDL_VIDEODRIVER="x11", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
           GRIDLINE_DEV_REAL_POINTER="1")
env.pop("WAYLAND_DISPLAY", None)
env.update(GRIDLINE_TEST_GAIN_GUI="1", GRIDLINE_TEST_PLAIN_GUI="1")
receivers = []


def start(name, first, each, song=SONG, args=(), more=None):
    cfg = os.path.join(OUT, "cfg_" + name)  # (its own: the run before was killed, which Gridline would report)
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": "studio"}}, f)
    script = os.path.join(OUT, name + ".txt")
    with open(script, "w") as f:
        f.writelines(sorted(first.splitlines(True), key=lambda l: int(l.split()[0])))
        f.write("".join("%d focusinfo\n%d rackdrop\n%d %s\n%d hint\n" % (k, k + 1, k + 2, each.replace("%d", str(k + 2)), k + 3) for k in range(70, LAST, 4)))
    return Reader([APP, song, "--layout-dev", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--dev-input", script, "--frames", str(LAST), *args],
                  {k: v for k, v in dict(env, **(more or {})).items() if v is not None} | dict(GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(cfg, "crash")))


def stop(a):
    with open(os.path.join(OUT, "run.log"), "a") as f:
        f.writelines(a.lines)
    if a.p.poll() is None:
        a.p.kill()
    a.p.wait(10)


FOLDER = "3 browser rows on\n4 browser addtab \"%s\"\n60 browser rows\n61 rackdrop\n" % MEDIA
app = start("input", FOLDER, "plgeom")


def receiver(x, y, size, how, parent=0):
    rc = Reader([HELPER, "--receive", str(x), str(y), str(size), how, str(parent)], env)
    receivers.append(rc)
    time.sleep(0.3)
    return rc


def heard(rc):
    return rc.lines[-1].rstrip("\n").split(" ", 1)[0] if rc.lines else ""


def frame():
    m = app.last(r"rackdrop frame (\d+):")
    return int(m.group(1)) if m else 0


def settle(k=16):
    f = frame()
    app.wait(lambda: frame() >= f + k)


def count():
    settle()
    return int(app.last(r"rackdrop frame \d+: channels (\d+)").group(1))


def dragging():
    settle()
    return app.last(r"focusinfo frame .* drag (\d) type").group(1) == "1"


try:
    row = app.wait(lambda: app.last(r"  row \"[^\"]*\" x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) path .*kick"), 90)
    free = app.wait(lambda: app.last(r"^  free ([\d.-]+) ([\d.-]+) ([\d.-]+) ([\d.-]+)"), 30)
    win, ox, oy = main_window()
    if not ok(row and free and win, "Gridline shows the folder and the rack"):
        raise SystemExit
    kx, ky = ox + (float(row.group(1)) + float(row.group(2))) / 2, oy + (float(row.group(3)) + float(row.group(4))) / 2
    fx, fy = ox + (float(free.group(1)) + float(free.group(3))) / 2 + 60, oy + float(free.group(2)) + 8
    n0 = count()

    def go(x0, y0, x1, y1, steps=12):
        for k in range(1, steps + 1):
            point(x0 + (x1 - x0) * k / steps, y0 + (y1 - y0) * k / steps)
            time.sleep(0.03)

    def pick(x, y):
        """Press on the file, start the drag, go to (x, y)."""
        go(kx - 30, ky, kx, ky, 6)
        settle()
        button(True)
        settle(4)
        go(kx, ky, kx + 20, ky, 5)
        go(kx + 20, ky, x, y)

    bx, by = ox + 1440 + 250, oy + 300
    if SYSTEM:
        stop(app)
        for system in ("win", "mac"):
            app = start("as_" + system, FOLDER, "mousestate", more={"GRIDLINE_DEV_DRAG_OUT_AS": system})
            row = app.wait(lambda: app.last(r"  row \"[^\"]*\" x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) path .*kick"), 90)
            win, ox, oy = main_window()
            kx, ky = ox + (float(row.group(1)) + float(row.group(2))) / 2, oy + (float(row.group(3)) + float(row.group(4))) / 2
            t = receiver(bx - 100, by - 100, 200, "t")
            n0 = count()

            def held():
                settle()
                return int(app.last(r"mousestate frame \d+: held (\d+)").group(1))

            def clicks():
                """One click on the other file's row picks it, and one on the first file's row that one again."""
                got = []
                for name in ("loop", "kick"):
                    r = app.last(r"  row \"[^\"]*\" x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) path .*" + name)
                    point(ox + (float(r.group(1)) + float(r.group(2))) / 2, oy + (float(r.group(3)) + float(r.group(4))) / 2)
                    settle()
                    button(True)
                    settle(4)
                    got.append(held())
                    button(False)
                    settle(4)
                    got.append(held())
                return got

            ok(clicks() == [1, 0, 1, 0], system + ": clicks come through before a drag")
            pick(bx, by)
            t.wait(lambda: heard(t) == "EP")
            settle()
            button(False)
            ok(t.wait(lambda: URI in t.lines[-1]) and not dragging(), system + ": let go over another window: it gets the file (%s)" % t.lines[-1:])
            g = clicks()
            ok(g == [1, 0, 1, 0] and count() == n0, system + ": then the first click in Gridline works (%s)" % g)
            for quick in (False, True):
                pick(bx, by)
                t.wait(lambda: heard(t).endswith("EP"))
                settle()
                if quick:
                    point(fx, fy)
                else:
                    go(bx, by, fx, fy)
                    settle()
                button(False)
                settle(30)
                n = count()
                # (let go in the very moment of coming back: the rack may not have shown a place for it yet, as in any quick drag)
                ok(n - n0 in ((0, 1) if quick else (1,)) and not dragging(),
                   system + (": over the window, then at once let go on the rack: never two channels (%d, was %d)" if quick else ": back and let go on the rack: one new channel (%d, was %d)") % (n, n0))
                n0 = n
                g = clicks()
                ok(g == [1, 0, 1, 0] and count() == n0, "... and the next clicks work (%s)" % g)
            pick(bx, by)
            t.wait(lambda: heard(t).endswith("EP"))
            key(0xFF1B)
            settle()
            go(bx, by, bx + 30, by + 10, 4)
            button(False)
            settle()
            g = clicks()
            ok(g == [1, 0, 1, 0] and count() == n0 and app.p.poll() is None, system + ": Escape there, let go outside: the same (%s)" % g)
            stop(app)
        # A clip moved where nobody looks after a drag out (Gridline as a plugin; here a scripted pointer): nothing is kept ready.
        app = start("geom", "", "plgeom")
        CLIP = r"  clip 403 x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) "
        app.wait(lambda: app.last(CLIP), 90)
        settle(20)
        c = app.last(CLIP)
        x, y = (float(c.group(1)) + float(c.group(2))) / 2, (float(c.group(3)) + float(c.group(4))) / 2
        stop(app)
        for real in (True, False):
            app = start("moved_" + ("real" if real else "plugin"), "" if real else "90 move %f %f\n96 down 0\n100 move %f %f\n104 move %f %f\n" % (x, y, x + 20, y, x + 40, y),
                        "mousestate\n%d plgeom", more={} if real else {"GRIDLINE_DEV_REAL_POINTER": None})
            app.wait(lambda: app.last(CLIP), 90)
            if real:
                win, ox, oy = main_window()
                go(ox + x - 20, oy + y, ox + x, oy + y, 4)
                settle()
                button(True)
                settle(4)
                go(ox + x, oy + y, ox + x + 40, oy + y, 6)
            app.wait(lambda: frame() > 160, 30)
            settle()
            n, m = int(app.last(r"mousestate .* clips-offered (\d+)").group(1)), float(app.last(r"  clip 403 x ([\d.]+)").group(1)) - float(c.group(1))
            ok(m > 20 and n == (1 if real else 0), "a clip moved in the playlist (%d px): %s (%d)" % (m, "its sound can go into another window" if real else "without a drag out nothing is kept for it", n))
            button(False)
            stop(app)
        raise Done
    a = receiver(bx - 100, by - 100, 200, "t")
    pick(bx, by)
    ok(a.wait(lambda: heard(a) == "EP"), "over another window: it hears of the drag (%s)" % heard(a))
    ok(dragging(), "Gridline's drag is still held meanwhile")
    button(False)
    ok(a.wait(lambda: a.lines and URI in a.lines[-1]), "let go there: it gets the file (%s)" % (a.lines[-1:] or ""))
    ok(not dragging() and count() == n0 and heard(a) == "EPD", "... once, and the project is as it was")
    settle(40)
    point(bx + 20, by)
    ok(not dragging() and heard(a) == "EPD", "nothing is left of the drag")

    pick(bx, by)
    a.wait(lambda: heard(a) == "EPDEP")
    go(bx, by, fx, fy)
    ok(a.wait(lambda: heard(a) == "EPDEPL"), "back over Gridline: the other window hears it left (%s)" % heard(a))
    settle()
    button(False)
    ok(count() == n0 + 1 and heard(a) == "EPDEPL", "let go on the rack: a new channel, as any browser file")
    n0 += 1

    cx, cy = int(fx - ox) - 60, int(fy - oy) - 60  # over the rack, where Gridline itself would take the file
    c = receiver(cx, cy, 120, "t", win)
    pick(fx, fy)
    c.wait(lambda: heard(c) == "EP")
    button(False)
    ok(c.wait(lambda: c.lines and URI in c.lines[-1]), "a window docked inside Gridline's: it gets the file")
    ok(count() == n0 and heard(c) == "EPD", "... and not the rack under it")
    c.p.stdin.close()
    c.p.wait(5)

    for how, what in (("r", "refuses"), ("s", "never answers")):
        q = receiver(bx - 100, by + 200, 200, how)
        pick(bx, by + 300)
        q.wait(lambda: heard(q) == "EP")
        t = time.time()
        button(False)
        ok(q.wait(lambda: heard(q) == "EPL") and not dragging() and count() == n0, "a window that %s: no drop, Gridline goes on (%.1f s)" % (what, time.time() - t))

    pick(bx, by)
    a.wait(lambda: heard(a).endswith("EP"))
    key(0xFF1B)  # Escape
    ok(a.wait(lambda: heard(a).endswith("EPL")) and not dragging(), "Escape: the drag is over (%s)" % heard(a))
    go(bx, by, bx + 40, by + 10, 4)
    button(False)
    ok(not dragging() and count() == n0 and heard(a).endswith("EPL"), "... and letting go does nothing")
    def clip():
        settle()
        m = app.last(r"  clip 403 x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) ")
        return tuple(float(m.group(k)) for k in range(1, 5))

    def at(c):  # its tick in the song
        g = app.last(r"plgeom frame \d+: valid 1 x0 ([\d.-]+) pxPerTick ([\d.]+)")
        return round((c[0] - float(g.group(1))) / float(g.group(2)))

    def files():
        return sorted(os.listdir(RENDERED)) if os.path.isdir(RENDERED) else []

    def grab(x, y):
        c0 = clip()
        mx, my = ox + (c0[0] + c0[1]) / 2, oy + (c0[2] + c0[3]) / 2
        go(mx - 20, my, mx, my, 6)
        settle()
        button(True)
        settle(4)
        go(mx, my, mx + 20, my, 5)
        go(mx + 20, my, x, y)
        return c0

    settle()
    undo0 = app.last(r"rackdrop frame \d+: channels \d+ undo (\d+)").group(1)
    k = receiver(bx - 100, by - 100, 200, "t")  # (above the first)
    c0 = grab(bx, by)
    k.wait(lambda: heard(k) == "EP")
    button(False)
    m = k.wait(lambda: k.lines and re.search(r"EPD file://(\S+)", k.lines[-1]))
    got = m.group(1) if m else ""
    ok(os.path.dirname(got).endswith("/Rendered") and len(files()) == 2, "a clip let go there: a file of the project's Rendered folder, its origin beside it (%s)" % files())
    if ok(os.path.isfile(got), "... which is there"):
        b = open(got, "rb").read()
        d = b.index(b"data")
        n = struct.unpack("<I", b[d + 4:d + 8])[0] // struct.unpack("<H", b[b.index(b"fmt ") + 20:b.index(b"fmt ") + 22])[0]
        ok(abs(n - 44100 * TICKS * 60 / ppq / float(song.get("tempo", 120))) < 5, "... and holds the second the clip plays (%d frames)" % n)
    c1, undo = clip(), app.last(r"rackdrop frame \d+: channels \d+ undo (\d+)").group(1)
    ok(c1 == c0 and undo == undo0, "the clip is where it was, nothing to undo (%s, was %s; undo %s, was %s)" % (c1, c0, undo, undo0))
    shutil.rmtree(RENDERED, ignore_errors=True)

    c0 = grab(bx, by)
    k.wait(lambda: heard(k).endswith("EP"))
    settle()
    ok(files() == [], "nothing is written while a clip is held over the window")
    key(0xFF1B)
    ok(k.wait(lambda: heard(k).endswith("EPL")) and clip() == c0, "Escape: the clip goes back (%s, %s, was %s)" % (heard(k), clip(), c0))
    button(False)
    ok(clip() == c0 and files() == [], "... and no file is left (%s)" % files())

    n1, q = count(), receiver(cx, cy, 120, "t", win)
    p0 = at(clip())
    grab(fx - 200, fy)  # over the rack: the clip is carried to it as its own drag
    settle()
    go(fx - 200, fy, fx, fy)
    q.wait(lambda: heard(q) == "EP")
    button(False)
    ok(q.wait(lambda: q.lines and "/Rendered/" in q.lines[-1]) and abs(at(clip()) - p0) < 12 and count() == n1,
       "over the rack, then the docked window: that one gets the file, the rack nothing (%s, %d channels, was %d; clip at tick %d, was %d)" % (q.lines[-1:], count(), n1, at(clip()), p0))  # (a drawn pixel is 6 ticks)
    q.p.stdin.close()
    q.p.wait(5)
    shutil.rmtree(RENDERED, ignore_errors=True)

    c0 = grab(bx, by)
    p0 = at(c0)
    k.wait(lambda: heard(k).endswith("EP"))
    settle()
    go(bx, by, ox + c0[1] + 60, oy + (c0[2] + c0[3]) / 2)
    settle()
    button(False)
    c1 = clip()
    ok(at(c1) != p0 and heard(k).endswith("EPL"), "back over the playlist: the clip is moved there (tick %d, was %d)" % (at(c1), p0))
    settle(30)
    ok(files() == [], "... and no file is left (%s)" % files())
    ok(os.path.exists(KICK) and os.path.exists(LOOP) and app.p.poll() is None, "the file is where it was, Gridline runs")

    if CLAP and os.path.exists(CLAP):
        stop(app)
        app = start("docked", "10 junction scan clap %s\n14 plugwin pick 1 0 clap:org.gridline.test.gain\n" % CLAP + FOLDER, "plugwin info", args=("--plugin", "gl.patcher"))
        row = app.wait(lambda: app.last(r"  row \"[^\"]*\" x ([\d.]+) ([\d.]+) y ([\d.]+) ([\d.]+) path .*kick"), 90)
        INSIDE = r"inside 1 host 0x[0-9a-f]+ at (\d+),(\d+) size (\d+)x(\d+) visible (\d+),(\d+) ([1-9]\d*)x([1-9]\d*) holes (\d+)"
        d = app.wait(lambda: app.last(INSIDE), 30)
        win, ox, oy = main_window()
        if ok(row and d and win, "an installed plugin's interface is docked in Gridline (%s)" % (d.group(0) if d else "")):
            settle(40)
            d = app.last(INSIDE)
            kx, ky = ox + (float(row.group(1)) + float(row.group(2))) / 2, oy + (float(row.group(3)) + float(row.group(4))) / 2
            dx, dy, dw, dh = (int(d.group(k)) for k in range(1, 5))
            n0 = count()
            pick(ox + dx + 40, oy + dy + 40)
            settle()
            d = app.last(INSIDE)
            button(False)
            ok(d and d.group(9) == "0" and app.last(r"focusinfo .* cursor (\d+)").group(1) == "10" and count() == n0 and not dragging(),
               "one that takes no files: it stays in view under the drag, the pointer says no, nothing happens")
            q = receiver(0, 0, min(dw, dh), "r", int(app.last(r"container 0x([0-9a-f]+)").group(1), 16))
            pick(ox + dx + 40, oy + dy + 40)
            q.wait(lambda: heard(q) == "EP")
            settle()
            h = app.last(r"^hint frame \d+: (.*)").group(1)
            button(False)
            settle()
            ok(h == os.path.basename(KICK) + " cannot be dropped here" and count() == n0, "one that refuses it: the status line says so (%s)" % h)
            q.p.stdin.close()
            q.p.wait(5)
            c = receiver(0, 0, min(dw, dh), "t", int(app.last(r"container 0x([0-9a-f]+)").group(1), 16))
            pick(ox + dx + 40, oy + dy + 40)
            c.wait(lambda: heard(c) == "EP")
            settle()
            holes = app.last(INSIDE)
            ok(heard(c) == "EP" and holes and holes.group(9) == "0", "over it: its view hears of the drag, nothing is cut out of it (%s)" % (holes and holes.group(0)))
            button(False)
            ok(c.wait(lambda: URI in c.lines[-1]) and count() == n0, "let go: the plugin gets the file, Gridline nothing")
            pick(ox + dx - 24, oy + dy - 12)
            settle()
            for k in range(60):  # slowly, slantwise, the way the label lies
                point(ox + dx - 24 + k, oy + dy - 12 + k // 2)
                time.sleep(0.02)
            ok(c.wait(lambda: heard(c) == "EPDEP"), "in slowly from its corner, behind the label: the same (%s)" % heard(c))
            settle()
            go(ox + dx + 36, oy + dy + 18, ox + dx - 30, oy + dy + 18)
            ok(c.wait(lambda: heard(c) == "EPDEPL"), "... and out again: it hears that (%s)" % heard(c))
            key(0xFF1B)
            settle()
            button(False)
            d = app.last(INSIDE)
            ok(d and d.group(9) == "0" and count() == n0 and app.p.poll() is None, "after Escape there the interface is whole, Gridline as it was")
    stop(app)

    song = json.load(open(SONG))
    song["mixer"][1]["slots"][0] = {"enabled": True, "mix": 1, "plugin": {"type": "gl.edison", "data": LOOP}}
    json.dump(song, open(os.path.join(OUT, "loupe.gridline.json"), "w"))
    app = start("loupe", "", "rectof loupedrag", os.path.join(OUT, "loupe.gridline.json"), ("--fx", "1", "0"))
    h = app.wait(lambda: app.last(r"loupedrag[^\d-]*([\d.]+)[ ,]+([\d.]+)[ ,]+([\d.]+)[ ,]+([\d.]+)"), 90)
    win, ox, oy = main_window()
    if ok(h and win, "the audio editor shows its drag handle"):
        settle(40)
        h = app.last(r"loupedrag[^\d-]*([\d.]+)[ ,]+([\d.]+)[ ,]+([\d.]+)[ ,]+([\d.]+)")
        print("   ", h.group(0))
        kx, ky = ox + (float(h.group(1)) + float(h.group(3))) / 2, oy + (float(h.group(2)) + float(h.group(4))) / 2
        e = receiver(bx - 100, by - 100, 200, "t")
        n0 = count()
        pick(bx, by)
        e.wait(lambda: heard(e) == "EP")
        button(False)
        ok(e.wait(lambda: e.lines and "EPD file://" in e.lines[-1] and ".wav" in e.lines[-1]) and count() == n0, "its handle dragged out: the window gets the edited file (%s)" % e.lines[-1:])
    stop(app)
except Done:
    pass
finally:
    stop(app)
    for q in receivers + [app]:
        if q.p.poll() is None:
            q.p.kill()
    xvfb.terminate()
print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures or not passed else 0)
