#!/usr/bin/env python3
# Gridline - K-475: the top bar, its menus and a submenu by keyboard (hidden app, isolated config folder and HOME, Studio).
#   * Play in the top bar keeps the keys it has the focus with, and Enter presses it (the bar gave them back to the last window);
#   * Enter on File opens its menu, Down walks its rows, Esc closes it and File has the focus again;
#   * a submenu: Right opens it, the arrows and Tab stay in it, Left goes back to its row, Esc closes the whole menu.
#   * Ctrl+F6 goes to the top bar, Esc gives the keys back to the window one came from: Up moves the piano roll's note again;
#   * by mouse nothing changes (K-297): after a click on Play, Up moves the note and Space stops the song.
#   python3 k475_menu_bar_app.py <gridline-app> <song> <out dir>
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


class Run:
    def __init__(self, tag, args=("--chan", "0")):
        self.args = list(args)
        self.d = os.path.join(OUT, tag)
        os.makedirs(os.path.join(self.d, "cfg", "gridline"))
        with open(os.path.join(self.d, "cfg", "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
        self.lines, self.fr, self.n = ["6 a11y tree on"], 14, 0

    def do(self, line, wait=9):
        self.lines.append("%d %s" % (self.fr, line))
        self.fr += wait
        return self

    def look(self):
        self.do("a11y state", 1).do("a11y tree dump %s" % os.path.join(self.d, "%d.tsv" % self.n), 2)
        self.n += 1
        return self

    def go(self):
        with open(os.path.join(self.d, "keys.txt"), "w") as f:
            f.write("\n".join(self.lines) + "\n")
        cfg = os.path.join(self.d, "cfg")
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
                   GRIDLINE_NO_SCREEN_READER="1", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg)
        r = subprocess.run([APP, SONG] + self.args + ["--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--layout", "studio",
                            "--frames", str(self.fr + 5), "--dev-input", os.path.join(self.d, "keys.txt")], env=env, capture_output=True, text=True, timeout=240)
        self.out = r.stdout
        on = [m == "1" for m in re.findall(r"^A11Y_STATE on=(\d)", r.stdout, re.M)]
        seen = []
        for n in range(self.n):
            path, rows = os.path.join(self.d, "%d.tsv" % n), []
            if os.path.exists(path):
                with open(path, encoding="utf-8") as f:
                    rows = [(l.rstrip("\n").split("\t") + [""] * 8)[:8] for l in f if not l.startswith("#")]
            f = [x for x in rows if "focused" in re.split(r"[ ,]", x[5])]
            seen.append({"on": on[n] if n < len(on) else None, "items": [x[1] for x in f if x[2] not in ("window", "pane", "menu")],
                         "windows": [x[1] for x in f if x[2] in ("window", "pane", "menu")], "all": rows})
        ok(r.returncode == 0 and len(on) == self.n, "%s: the app ran (%s, %d looks)" % (os.path.basename(self.d), r.returncode, len(on)))
        return seen


shutil.rmtree(OUT, ignore_errors=True)
last = lambda x: (x["items"] + x["windows"])[0] if x["items"] else (x["windows"] or [""])[-1]
state = lambda x, name: next((y[5] for y in x["all"] if y[1] == name), "?")

r = Run("play").do("a11y tree focus topBar/play", 14).look().do("key enter", 14).look()
a = r.go()
ok(last(a[0]) == "topBar/play", "Play has the focus (%s)" % last(a[0]))
ok(last(a[1]) == "topBar/play" and state(a[0], "topBar/play") != state(a[1], "topBar/play"), "Enter presses it (%s -> %s)" % (state(a[0], "topBar/play"), state(a[1], "topBar/play")))

r = Run("file").do("a11y tree focus menuBar/file", 14).look().do("key enter", 17).look()
for _ in range(2):
    r.do("key down").look()
a = r.do("key escape", 12).look().go()
ok("expanded" not in state(a[0], "menuBar/file") or "collapsed" in state(a[0], "menuBar/file"), "File is closed at first (%s)" % state(a[0], "menuBar/file"))
ok("expanded" in state(a[1], "menuBar/file"), "Enter opens it (%s)" % state(a[1], "menuBar/file"))
ok(len({last(x) for x in a[1:4]}) == 3 and all(last(x) != "menuBar/edit" for x in a[1:4]), "Down walks its rows (%s)" % [last(x) for x in a[1:4]])
ok(a[4]["on"] and last(a[4]) == "menuBar/file" and "expanded" not in state(a[4], "menuBar/file"), "Esc closes it, File has the focus (%s, %s)" % (a[4]["on"], last(a[4])))

r = Run("submenu").do("a11y tree focus channelRack/menubtn", 14).look().do("key enter", 17)
for _ in range(3):
    r.do("key down")
r.look()
for k in ("right", "down", "tab", "left"):
    r.do("key " + k, 14).look()
a = r.do("key escape", 12).look().go()
row = last(a[1])
ok("/menu[" in row and "expanded" not in state(a[1], row), "a row with a submenu has the focus (%s)" % row)
ok(all(last(x).startswith(row + "/") for x in a[2:5]) and len({last(x) for x in a[2:5]}) == 3, "Right opens it; Down and Tab go on in it (%s)" % [last(x) for x in a[2:5]])
ok(last(a[5]) == row, "Left goes back to its row (%s)" % last(a[5]))
ok(a[6]["on"] and last(a[6]) == "channelRack/menubtn", "Esc closes the menu, its button has the focus (%s, %s)" % (a[6]["on"], last(a[6])))

# the piano roll with a note drawn by the mouse, which stays selected
PIANO = ("--show", "piano", "--hide", "rack")
ctrl = "super" if sys.platform == "darwin" else "ctrl"
pitches = lambda out: [int(x) for x in re.findall(r"note \d+ start \d+ len \d+ pitch (\d+) .* sel 1", out)]
keys = lambda out: re.findall(r'^playstate frame \d+: playing (\d) .* focus "([^"]*)"', out, re.M)


def draw(tag):
    return Run(tag, PIANO).do("toasts clear", 3).do("move 500 300", 2).do("down 0", 1).do("up 0", 4).do("notes", 2).do("playstate", 2)


r = draw("escape").do("mod %s 1" % ctrl, 1).do("key f6", 1).do("mod %s 0" % ctrl, 12).look().do("playstate", 2)
r.do("key tab", 12).look().do("key escape", 8).look().do("playstate", 2).do("key up", 4).do("notes", 2)
a, p, k = r.go(), pitches(r.out), keys(r.out)
ok(len(k) == 3 and "topbar" in k[1][1] and a[0]["on"] and last(a[1]).startswith(("topBar/", "menuBar/")), "Ctrl+F6 goes to the top bar, Tab on in it (%s, %s)" % (k, last(a[1])))
ok(len(k) == 3 and k[2][1] == k[0][1] and "Piano" in k[0][1] and not a[2]["on"], "Esc: the piano roll has the keys again (%s)" % k)
ok(len(p) == 2 and p[1] == p[0] + 1, "and Up moves its note (%s)" % p)

r = draw("mouse").do("atpath topBar/play", 2).do("down 0", 1).do("up 0", 8).do("playstate", 2).do("key up", 4).do("notes", 2).do("key space", 6).do("playstate", 2).look()
a, p, k = r.go(), pitches(r.out), keys(r.out)
ok([x[0] for x in k] == ["0", "1", "0"], "a click on Play plays, Space stops (%s)" % k)
ok(len(k) == 3 and k[1][1] == k[0][1] and "Piano" in k[0][1] and a[0]["on"] is False, "the click leaves the keys with the piano roll (%s)" % k)
ok(len(p) == 2 and p[1] == p[0] + 1, "Up moves its note (%s)" % p)

print("%d failed" % len(failures))
sys.exit(1 if failures else 0)
