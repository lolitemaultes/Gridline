#!/usr/bin/env python3
# Gridline - K-475: Tab goes on from a field of several lines (Project info's comments, Save as template's description). The app
# runs hidden (isolated config folder and HOME, SDL's dummy audio driver, Studio, real key events through --dev-input).
#   python3 k475_field_lines_app.py <gridline-app> <song> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
CTRL = "super" if sys.platform == "darwin" else "ctrl"
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


class Script:
    def __init__(self, tag):
        self.d = os.path.join(OUT, tag)
        os.makedirs(os.path.join(self.d, "cfg", "gridline"))
        with open(os.path.join(self.d, "cfg", "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
        shutil.copy(SONG, os.path.join(self.d, "song.gridline.json"))
        self.fr, self.lines = 6, []

    def do(self, line, wait=5):
        self.lines.append("%d %s" % (self.fr, line))
        self.fr += wait
        return self

    def chord(self, key, *mods, wait=8):
        for m in mods:
            self.do("mod %s 1" % m, 1)
        self.do("key %s" % key, 1)
        for m in reversed(mods):
            self.do("mod %s 0" % m, 1)
        self.fr += wait
        return self

    def tab(self, n=1):
        for _ in range(n):
            self.do("key tab").do("a11y state", 2)
        return self

    def state(self):
        return self.do("a11y state")

    def run(self, quits=True, shot=None, theme=None):
        dump = os.path.join(self.d, "tree.tsv")
        if quits:
            self.do("quit discard")
        if theme:
            with open(os.path.join(self.d, "cfg", "gridline", "settings.json"), "w") as f:
                f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio", "theme.mode": "%s"}}\n' % theme)
        with open(os.path.join(self.d, "keys.txt"), "w") as f:
            f.write("\n".join(l.replace("@DUMP", dump) for l in self.lines) + "\n")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
                   GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=os.path.join(self.d, "cfg"), HOME=os.path.join(self.d, "cfg"))
        r = subprocess.run([APP, os.path.join(self.d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900",
                            "--layout", "studio", "--frames", str(self.fr + 30), "--dev-input", os.path.join(self.d, "keys.txt")]
                           + (["--screenshot", shot] if shot else []),
                           env=env, capture_output=True, text=True, timeout=300)
        with open(os.path.join(self.d, "log"), "w") as f:
            f.write(r.stdout + r.stderr)
        self.tree = []
        if os.path.exists(dump):
            with open(dump, encoding="utf-8") as f:
                self.tree = [l.rstrip("\n").split("\t") for l in f if not l.startswith("#")]
        self.states = [(m[0] == "1", m[1], int(m[2])) for m in re.findall(r"^A11Y_STATE on=(\d) pane=(.*?) item=(\d+)", r.stdout, re.M)]
        ok(r.returncode == 0, "%s: the app ran (%s)" % (os.path.basename(self.d), r.returncode))
        return r.stdout


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
# A field of several lines is one stop (it is two items with one id, and Tab went from it to itself for good): every control
# is reached both ways, and Tab ends the typing in it and goes on.
MENU = lambda s: s.do("a11y tree focus menuBar/file").do("key enter").do("a11y tree press menuBar/file/saveAsTemplate", 20)
for tag, name, opens, pane, field in [("lines_info", "Project info", lambda s: s.chord("f11", wait=20), "Project info", "projectInfo/comments"),
                                      ("lines_template", "Save as template", MENU, "j24savetpl", "j24savetpl/tdesc")]:
    s = opens(Script(tag).do("a11y tree on", 4)).tab(24).do("a11y items")
    for _ in range(24):
        s.chord("tab", "shift", wait=4).state()
    s.do("a11y tree focus %s" % field, 8).state().do("key enter").do("text Two").do("key tab").state().do("a11y tree dump @DUMP")
    out = s.run()
    ids = {int(i) for i in re.findall(r"^A11Y_ITEM (\d+) ", out, re.M)}
    fwd, back, (at, on) = s.states[:24], s.states[24:48], s.states[48:50] if len(s.states) > 49 else ((0, "", 0), (0, "", 0))
    ok(len(ids) > 4 and ids <= {x[2] for x in fwd if x[1] == pane}, "%s: Tab reaches each of its %d controls (%d)" % (name, len(ids), len({x[2] for x in fwd})))
    ok(len(ids) > 4 and ids <= {x[2] for x in back if x[1] == pane}, "%s: Shift+Tab too (%d)" % (name, len({x[2] for x in back})))
    text = [r[4] for r in s.tree if len(r) > 4 and r[1] == field]
    ok(on[0] and on[1] == pane and on[2] in ids and on[2] != at[2] and len(text) == 1 and "Two" in text[0],
       "%s: Tab ends the typing in the field and goes on (%s -> %s, %s)" % (name, at[2], on[2], text))

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
