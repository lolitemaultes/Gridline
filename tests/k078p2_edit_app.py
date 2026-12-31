#!/usr/bin/env python3
# Gridline - editing picks, in the real app (hidden, isolated config folder and HOME, SDL's
# dummy audio driver, fixed frame time), driven while it runs (--dev-input-live) with real SDL pointer events
# and the modifier keys held as a person holds them:
#   pointer  Studio's Select tool is unchanged: Ctrl+drag (Cmd on macOS) on a note draws a box, no copy, and a
#            plain drag on a note moves nothing (a box).
#   python3 k078p2_edit_app.py <gridline-app> <demo song> <test song> <sound.wav> <out dir> pointer
import json
import os
import re
import shutil
import subprocess
import sys
import time

APP, DEMO, TEST_SONG, SOUND, OUT, GROUP = sys.argv[1:7]
SHOTS = os.environ.get("GL_SHOTS", "")  # a folder: screenshots of each state (for a person to look at)
CMD = "super" if sys.platform == "darwin" else "ctrl"  # Cmd on macOS (the app reads it as its Ctrl), else Ctrl
BAR = 384
failures = []


def fail(msg):
    failures.append(msg)
    print("FAIL: " + msg)
    sys.stdout.flush()


def ok(msg):
    print("ok - " + msg)
    sys.stdout.flush()


def want(what, got, expect):
    if got == expect:
        ok("%s (%s)" % (what, got))
    else:
        fail("%s: want %s, got %s" % (what, expect, got))


class App:
    """A hidden gridline-app driven while it runs, through --dev-input-live, with a fixed frame time."""

    def __init__(self, tag, layout, song, extra=None, args=()):
        self.work = os.path.join(OUT, tag)
        shutil.rmtree(self.work, ignore_errors=True)
        cfg = os.path.join(self.work, "cfg")
        os.makedirs(os.path.join(cfg, "gridline"))
        os.makedirs(os.path.join(cfg, "home"))
        values = {"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout, "keys.profile": layout, "ui.menuStyle": layout}
        values.update(extra or {})
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            json.dump({"format": "gridline-settings", "values": values}, f)
        self.live = os.path.join(self.work, "live.txt")
        start = os.path.join(self.work, "start.txt")
        with open(start, "w") as f:
            f.write("2 toasts clear\n4 typing off\n")
        env = dict(os.environ)
        env.update(SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
                   HOME=os.path.join(cfg, "home"))
        cmd = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--fixed-dt", "16", "--layout", layout,
               "--layout-dev", "--dev-input", start, "--dev-input-live", self.live] + list(args)
        self.outp = os.path.join(self.work, "out.log")
        self.out = open(self.outp, "w")
        self.proc = subprocess.Popen(cmd, env=env, stdout=self.out, stderr=subprocess.STDOUT)
        end = time.time() + 120
        while time.time() < end and "frame" not in self.text():
            if self.proc.poll() is not None:
                raise RuntimeError("%s: gridline-app exited (%s)" % (tag, self.proc.returncode))
            self.send("hint")
            time.sleep(0.05)
        self.frames(20)

    def text(self):
        with open(self.outp, errors="replace") as f:
            return f.read()

    def send(self, *lines, timeout=60):
        tmp = self.live + ".tmp"
        with open(tmp, "w") as f:
            f.write("".join("0 %s\n" % ln for ln in lines))
        os.rename(tmp, self.live)
        end = time.time() + timeout
        while os.path.exists(self.live):
            if self.proc.poll() is not None:
                raise RuntimeError("gridline-app exited (%s)" % self.proc.returncode)
            if time.time() > end:
                raise RuntimeError("the app stopped reading its input")
            time.sleep(0.001)

    def ask(self, cmd, pat):
        n = len(self.text())
        self.send(cmd)
        end = time.time() + 20
        while time.time() < end:
            t = self.text()[n:]
            if re.search(pat, t):
                self.frames(2)
                return self.text()[n:]
            time.sleep(0.01)
        raise RuntimeError("no answer to " + cmd)

    def frames(self, n):
        for _ in range(n):
            self.send("hint")

    def move(self, x, y, settle=3):
        self.send("sdlmove %d %d" % (round(x), round(y)))
        self.frames(settle)

    def click(self, x, y, settle=8, button=0):
        self.move(x, y, 2)
        self.send("sdldown %d" % button)
        self.frames(2)
        self.send("sdlup %d" % button)
        self.frames(settle)

    def dclick(self, x, y, settle=20):
        self.move(x, y, 2)
        self.send("sdldown 0", "sdlup 0", "sdldown 0", "sdlup 0")
        self.frames(settle)

    def item(self, label, settle=8):
        """Clicks the item so labelled (menu rows first), as a person would."""
        t = self.ask('atitem "%s"' % label, r"frame")
        if re.search(r'atitem frame \d+: "%s" not shown' % re.escape(label), t):
            raise RuntimeError('no "%s" item drawn' % label)
        self.frames(1)
        self.send("down 0")
        self.frames(2)
        self.send("up 0")
        self.frames(settle)

    def drag(self, x0, y0, dx, dy, mods=(), steps=24):
        """Press, hold, many small motions (a frame each), release; `mods` held throughout."""
        self.move(x0, y0, 3)
        for m in mods:
            self.send("mod %s 1" % m)
        self.frames(2)
        self.send("sdldown 0")
        self.frames(3)
        for i in range(1, steps + 1):
            f = i / steps
            self.send("sdlmove %d %d" % (round(x0 + dx * f), round(y0 + dy * f)))
            self.send("hint")
        self.frames(3)
        self.send("sdlup 0")
        self.frames(3)
        for m in mods:
            self.send("mod %s 0" % m)
        self.frames(6)

    def notes(self):
        t = self.ask("notes", r"notes frame \d+[^\n]*\n")
        return sorted((int(m.group(1)), int(m.group(2)), int(m.group(3))) for m in
                      re.finditer(r"  note \d+ start (\d+) len (\d+) pitch (\d+)", t))

    def undo_pos(self):
        t = self.ask("dump", r"dump frame \d+: [^\n]*undo \d+")
        return int(re.search(r"dump frame \d+: [^\n]*undo (\d+)", t).group(1))

    def lane(self):
        t = self.ask("lane", r"lane frame \d+: [^\n]*\n")
        m = re.search(r"lane frame \d+: x0 ([-0-9.]+) pxPerTick ([0-9.]+) [^\n]* pitchY0 ([-0-9.]+) rowH ([0-9.]+)[^\n]* grid ([-0-9.]+) "
                      r"([-0-9.]+) ([-0-9.]+) ([-0-9.]+)", t)
        if not m:
            raise RuntimeError("no piano roll geometry: " + t[-300:])
        return [float(v) for v in m.groups()]

    def save(self, path):
        self.ask('save "%s"' % path, r"save frame \d+: ")
        with open(path) as f:
            return json.load(f)

    def shot(self, name):
        if SHOTS:
            os.makedirs(SHOTS, exist_ok=True)
            self.send('shot "%s"' % os.path.join(SHOTS, name + ".ppm"))
            self.frames(3)

    def quit(self):
        try:
            self.send("quit discard", timeout=10)
            self.proc.wait(timeout=30)
        except Exception:
            self.proc.terminate()
            self.proc.wait(timeout=10)
        self.out.close()


# ---------------------------------------------------------------- Studio's Select tool on a note

def pick_note(a):
    """A note well inside the piano roll's grid, with room for a drag one bar on and two rows up: its press
    point (a little after its start: never its right end, which resizes) and the drag's pixels."""
    x0, ppt, py0, rowH, gx0, gy0, gx1, gy1 = a.lane()
    for s, ln, p in a.notes():
        x = x0 + (s + min(ln * 0.3, 24)) * ppt
        y = py0 + (127 - p) * rowH + rowH / 2
        if gx0 + 10 < x and x + BAR * ppt < gx1 - 20 and gy0 + 3 * rowH < y < gy1 - 10 and ln * ppt > 12:
            return (s, ln, p), x, y, BAR * ppt, -2 * rowH
    raise RuntimeError("no note to drag in view")


def check_pointer():
    # Studio: unchanged (its Select tool: Ctrl+drag draws a box with any tool, no copy)
    a = App("studio", "studio", TEST_SONG, args=("--edit", "0", "6", "--hide", "rack"))
    try:
        a.send("mknotes 4 384 192", "pianotool select")
        a.frames(4)
        note, x, y, dx, dy = pick_note(a)
        before, u0 = a.notes(), a.undo_pos()
        a.drag(x, y, dx, dy, (CMD,))
        want("Studio: Select tool, Cmd/Ctrl+drag on a note copies nothing and moves nothing", (a.notes() == before, a.undo_pos() - u0), (True, 0))
        a.drag(x, y, dx, dy)
        want("Studio: Select tool, a plain drag on a note moves nothing (a box)", a.notes() == before, True)
    finally:
        a.quit()


os.makedirs(OUT, exist_ok=True)

try:
    {"pointer": check_pointer}[GROUP]()
except RuntimeError as e:
    fail(str(e))
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
