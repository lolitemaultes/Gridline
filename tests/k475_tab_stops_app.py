#!/usr/bin/env python3
"""Gridline: K-475, Tab stops only on controls, and each one has a name.

A panel or toolbar with ordinary buttons in it was a stop itself: the ring stood around the whole row and a screen reader
had nothing to say. Tab walks the Master chain (the chain added with the mouse first) and the other windows below once
round; every stop must be one named control in the accessibility tree. Then four panels that scroll, at two window
heights: Tab reaches every control a tall window shows, and the panel scrolls each one into view (at 700 px, Tab never
came to 44 patterns of the Playlist's picker; Down is tried there too). Shift+Tab, in the picker and the Plugin manager
(whose buttons below the folder list it left out), reaches them all as well.

Two tests, as one took too long: "panels" is the four panels that scroll, "windows" all the rest.

  python3 -I k475_tab_stops_app.py <gridline-app> <Gridline.gridline.json> <out dir> windows|panels
"""
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
PART = sys.argv[4]
bad = 0
SEEN = {}  # the last walk's way to run the app again and to read a tree
VALUES = {}  # by name: the buttons' values


def ok(cond, what):
    global bad
    bad += not cond
    print("%s - %s" % ("ok" if cond else "not ok", what), flush=True)


def walk(tag, window, before, steps, h=900, part="", back=False, extra=()):
    d = os.path.join(OUT, tag)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "studio"}}\n')
    song = shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    lines, fr = ["6 a11y tree on", *([] if extra else ["8 layout open " + window]), *before, "26 move 720 %d" % (h - 3), "28 a11y tree dump " + os.path.join(d, "all.tsv")], 34
    first = os.path.join(d, "first.txt")

    def go(lines, frames):
        with open(first, "w") as f:
            f.write("\n".join(lines) + "\n")
        env = dict(os.environ, CI="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_SCREEN_READER="1",
                   GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=d)
        r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x%d" % h, "--frames", str(frames),
                            "--dev-input", first, *extra], env=env, capture_output=True, text=True, timeout=900)
        ok(r.returncode == 0, "%s: the app ran" % tag)
        return r.stdout

    def tree(name):
        path, rows, inside = os.path.join(d, name), [], False
        for l in open(path, encoding="utf-8").read().splitlines()[1:] if os.path.exists(path) else []:
            f = (l.split("\t") + [""] * 8)[:8]
            if f[0] == "1":
                inside = f[1] == window
            elif inside:
                rows.append(f)
        return rows

    SEEN.update(go=go, tree=tree)
    go(lines, 32)
    rows = [r for r in tree("all.tsv") if r[2] in ("button", "toggle", "checkbox", "comboBox", "slider", "textField", "tab")]
    if part and not steps:  # only: what is in this panel
        return [r[1] for r in rows if r[1].startswith(part)]
    ok(len(rows) > 1, "%s: its controls are in the tree (%d)" % (tag, len(rows)))
    if not rows:
        return []
    lines.append("30 a11y tree focus " + rows[0][1])
    n = steps if part else min(steps, len(rows))
    if part:
        lines[-1] = "30 a11y tree focus " + [r[1] for r in rows if r[1].startswith(part)][0]
    for i in range(n):
        lines += ["%d a11y state" % fr, "%d a11y clear" % fr, "%d mod shift %d" % (fr, back), "%d a11y tree dump %s" % (fr, os.path.join(d, "%d.tsv" % i)), "%d key tab" % (fr + 1)]
        fr += 5
    said = go(lines, fr + 9)
    items = re.findall(r"^A11Y_STATE on=1 .*item=(\d+)", said, re.M)
    stops = [[(r[1], r[3]) for r in tree("%d.tsv" % i) if "focused" in re.split(r"[ ,]", r[5])] for i in range(n)]
    empty = [(i, stops[i - 1] if i else None) for i, s in enumerate(stops) if not s]
    ok(len(items) == n and not empty, "%s: every one of %d stops is a control (%d empty, after: %s)" % (tag, n, len(empty), [e[1] for e in empty][:4]))
    ok(all(s[0][1] for s in stops if s), "%s: every stop has a name (%s)" % (tag, [s[0][0] for s in stops if s and not s[0][1]][:4]))
    if part:
        clear = re.findall(r"^A11Y_CLEAR above=(-?\d+) below=(-?\d+) scroll=\d+ of=(\d+)", said, re.M)
        cut = [(s[0][0], c[:2]) for s, c in zip(stops[1:], clear[1:]) if s and s[0][0].startswith(part) and int(c[2]) > 0 and min(int(c[0]), int(c[1])) < -4]
        ok(len(clear) == n and not cut, "%s: every control reached is in view (above, below: %s)" % (tag, cut[:4]))  # (-4: the ring round the first row)
        if part == "playlist/picker":  # and Down, from the last row shown
            row = [r[1] for r in rows if "/row[" in r[1]][-1]
            fr = 34
            lines = lines[:lines.index(next(x for x in lines if x.startswith("30 ")))] + ["30 a11y tree focus " + row]
            for i in range(12):
                lines += ["%d key down" % fr, "%d a11y tree dump %s" % (fr + 4, os.path.join(d, "down%d.tsv" % i))]
                fr += 5
            go(lines, fr + 3)
            down = {r[1] for i in range(12) for r in tree("down%d.tsv" % i) if "focused" in re.split(r"[ ,]", r[5])}
            new = [x for x in down if "/row[" in x and x not in {r[1] for r in rows}]
            ok(len(new) >= 4, "%s: Down goes on past the last row shown (%d new ones)" % (tag, len(new)))
        return [s[0][0] for s in stops if s]
    VALUES.update({r[3]: r[4] for r in rows if r[2] == "button"})
    return [s[0][1] for s in stops if s]


shutil.rmtree(OUT, ignore_errors=True)
if PART == "panels":
    for w, part in (("Playlist", "playlist/picker"), ("Mixer", "mixer/inspector"), ("Settings", "settings/"), ("Plugin manager", "pluginManager/")):
        name = w.replace(" ", "_")
        every = walk(name + "_tall", w, [], 0, 2000, part)
        for h in (700, 900):
            got = walk("%s_%d" % (name, h), w, [], 130 if w == "Playlist" else 95 if w == "Mixer" else 45, h, part)
            lost = [x for x in every if x not in got]
            if h == 700 and w in ("Playlist", "Plugin manager"):  # and backwards
                got = walk("%s_back" % name, w, [], 130 if w == "Playlist" else 45, h, part, True)
                gone = [x for x in every if x not in got]
                ok(not gone, "%s at %d px: Shift+Tab reaches them all too (%d missing: %s)" % (w, h, len(gone), gone[:3]))
            ok(len(every) > 15 and not lost, "%s at %d px: Tab reaches all %d controls of the panel (%d missing: %s)" % (w, h, len(every), len(lost), lost[:3]))
    print("%d failed" % bad)
    sys.exit(1 if bad else 0)
names = walk("chain", "Master chain", ["14 move 337 102", "16 down 0", "18 up 0", "20 move 244 320", "21 down 0", "23 up 0"], 40)  # (the Compressor switched off)
want = ["Preset", "Remove", "Tilt", "Target", "Parametric EQ", "Compressor", "Stereo Width", "Limiter", "Level Meter"]
ok(not [w for w in want if w not in names], "Master chain: its list, target and effects go by their names (missing: %s)" % [w for w in want if w not in names])
ok(VALUES.get("Compressor") == "bypassed" and VALUES.get("Limiter") == "", "Master chain: the Compressor, switched off, reads as bypassed, the Limiter does not (%s, %s)" % (VALUES.get("Compressor"), VALUES.get("Limiter")))
for w in ("Playlist", "Mixer", "Channel rack", "Browser", "Settings"):
    walk(w.replace(" ", "_"), w, [], 60)
# an editor with a Tab of its own (Plasma: its other view): with keyboard focus on, Tab is the focus's alone and goes on
# into the editor (it went to the other view, the focus was lost, and Tab began at the title bar again)
every = [r for r in walk("plasma_all", "channelsettings", [], 0, 900, "channelSettings", extra=["--plugin", "gl.plasma"]) if "/params/" in r]
got = walk("plasma", "channelsettings", [], 120, 900, "channelSettings", extra=["--plugin", "gl.plasma"])
came = len([x for x in every if x in got])
ok(len(every) > 40 and came > 20, "Plasma: Tab goes on from its header into the editor (%d of its %d controls in 120 steps)" % (came, len(every)))
# the pointer: a click on the Playlist picker's cut-off last row ends keyboard focus and scrolls nothing under it
def places(name):
    return {r[1]: r[7] for r in SEEN["tree"](name) if "/row[" in r[1]}
walk("click", "Playlist", [], 1, 700, "playlist/picker")
rows = [r for r in SEEN["tree"]("all.tsv") if "/row[" in r[1] and r[1].startswith("playlist/picker")]
x0, y0, x1, y1 = [float(v) for v in rows[-1][7].split(",")]
said = SEEN["go"](["6 a11y tree on", "8 layout open Playlist", "30 a11y tree focus " + rows[0][1], "36 a11y state", "36 a11y tree dump " + os.path.join(OUT, "click", "before.tsv"),
                   "37 move %d %d" % (x0 + 20, y0 + 3), "39 down 0", "41 up 0", "48 a11y state", "48 a11y tree dump " + os.path.join(OUT, "click", "after.tsv")], 52)
was, now = places("before.tsv"), places("after.tsv")
state = re.findall(r"^A11Y_STATE on=(\d)", said, re.M)
ok(state == ["1", "0"], "a click ends keyboard focus (%s)" % state)
ok(was and was == now, "a click on the last row of the picker scrolls nothing (%d rows, %d moved)" % (len(was), len([k for k in was if now.get(k) != was[k]])))
# the Mixer: Ctrl+F6 leaves it from a track far to the right, one Tab came to
walk("far", "Mixer", [], 1)
strips = [r for r in SEEN["tree"]("all.tsv") if r[1].endswith("/plate")]
lines, fr = ["6 a11y tree on", "8 layout open Mixer", "30 a11y tree focus " + strips[-1][1]], 34
for _ in range(12):
    lines, fr = lines + ["%d key tab" % fr], fr + 4
lines += ["%d a11y state" % fr, "%d mod ctrl 1" % (fr + 1), "%d key f6" % (fr + 2), "%d mod ctrl 0" % (fr + 4), "%d a11y state" % (fr + 8)]
panes = re.findall(r"^A11Y_STATE on=1 pane=(.*?) item=", SEEN["go"](lines, fr + 12), re.M)
ok(len(panes) == 2 and "Mixer" in panes[0] and "Mixer" not in panes[1], "Ctrl+F6 leaves the Mixer from a far track (%s)" % panes)
print("%d failed" % bad)
sys.exit(1 if bad else 0)
