#!/usr/bin/env python3
# Gridline - K-680: lists with a row per automated or linked parameter, in the real app (hidden, a config folder of its own, SDL's dummy
# audio driver). Two rows for the same parameter of two channels (both volumes) must not share an id: their menus came up as one, with
# the other channel's first, and one drag moved both.
#   A. Channel rack: a right-click on the second automation row (its name, its curve) opens that row's menu alone, "Clear in this pattern"
#      clears that channel's automation and leaves the other's; a left click opens that row in the editor.
#   B. The macro page: dragging the second target's range changes that one; its remove button removes that one.
#   C. No id stands at two places in the rack, on the macro page and in the layer editor.
#   python3 k680_param_rows_app.py <gridline-app> <Gridline.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
PATTERN, OWNER, ONE, TWO = 75, 47, 28, 29  # the demo's "Swell", "Riser"; Kick and Snare
failures = runs = 0
shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
with open(SONG, encoding="utf-8") as f:
    song = json.load(f)
names = {c["id"]: c["name"] for c in song["channels"]}
for p in song["patterns"]:
    p.pop("automation", None)
    if p["id"] == PATTERN:
        p["automation"] = [{"owner": o, "index": 0, "name": names[o] + " level", "points": [[0, 0.2, 0, 0], [700, 0.8, 0, 0]]} for o in (ONE, TWO)]
song["modLinks"] = [{"sourceOwner": OWNER, "sourceSlot": -2, "sourceOutput": 0, "owner": o, "index": 0, "min": 0.2, "max": 0.8} for o in (ONE, TWO)]
with open(os.path.join(OUT, "rows.gridline.json"), "w", encoding="utf-8") as f:
    json.dump(song, f)
layer = next(c for c in song["channels"] if c["id"] == OWNER)
layer["layer"] = [ONE, TWO]
layer["plugin"] = dict(layer["plugin"], type="")  # a layer channel: its window is the layer editor
with open(os.path.join(OUT, "layer.gridline.json"), "w", encoding="utf-8") as f:
    json.dump(song, f)
INDEX = [c["id"] for c in song["channels"]].index(OWNER)


def check(ok, what):
    global failures
    failures += 0 if ok else 1
    print(("ok - " if ok else "FAIL: ") + what[:900])


def run(lines, frames, *extra, file="rows"):
    global runs
    runs += 1
    d = os.path.join(OUT, "r%d" % runs)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("\n".join(lines) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=d, HOME=os.path.join(d, "home"),
               GRIDLINE_PLUGIN_WINDOW_SIZE="1")
    p = subprocess.run([APP, os.path.join(OUT, file + ".gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x1400", "--frames", str(frames),
                        "--hide", "browser", "--hide", "mixer", "--dev-input", os.path.join(d, "in.txt")] + list(extra),
                       env=env, capture_output=True, text=True, errors="replace", timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(p.stdout + p.stderr)
    if p.returncode != 0:
        check(False, "the app ran (exit %d, %s)" % (p.returncode, d))
    return p.stdout


def scan(what, window, lines, *extra, file="rows"):
    out = run(lines + ['20 idsweep "%s" scan 1' % window, "60 idsweep stop"], 64, *extra, file=file)
    looked = out.count("idsweep start") and re.search(r"checked (\d+)", out)
    twice = [(label, re.findall(r"idsweep   item (\S+ \S+)", at)) for label, at in re.findall(r'idsweep static frame .* label "([^"]*)"\n((?:idsweep   item .*\n)*)', out)]
    check(looked and int(looked[1]) > 20 and not twice, "%s: no id at two places: %s (%s items)" % (what, twice[:4], looked and looked[1]))


# A
RACK = ("--rack", "w1300,h1200")
out = run(["4 selpattern %d" % PATTERN, "10 rack"], 14, *RACK)
geom = re.search(r"geom originX ([\d.]+) .*?rowPitch ([\d.]+)", out)
rows = re.search(r"autosep .* x ([\d.]+) ([\d.]+) .*autoRows (\d+) autoY0 ([\d.]+)", out)
check(geom is not None and rows is not None and rows[3] == "2", "the rack shows the two rows")
if failures:
    sys.exit(1)
y = int(float(rows[4]) + float(geom[2]) + 13)  # the second row's middle


def click(x, button, more, last):
    return run(["2 popupcheck on", "4 selpattern %d" % PATTERN, "14 move %d %d" % (x, y), "18 move %d %d" % (x, y), "20 down %d" % button, "21 up %d" % button] + more, last, *RACK)


for what, x in (("name", int(float(geom[1])) + 120), ("curve", int(float(rows[2])) - 200)):
    out = click(x, 1, ["30 popups", '32 atitem "Clear in this pattern"', "35 down 0", "36 up 0", "44 patauto"], 48)
    look = re.search(r'popup 0x\w+ "##pamenu2?" asked (\d+) shown (\d+)\npopups frame 30 open 1', out)
    check(look is not None and look.groups() == ("1", "1"), "a right-click on the second row's %s opens one row's menu: asked, shown %s" % (what, look and look.groups()))
    left = re.findall(r"  pa %d (\d+) 0 " % PATTERN, out)
    check(left == [str(ONE)], "... and its Clear clears that row's channel: automation left for channel %s" % left)
    check("popupshare" not in out, "... no menu is asked for by two rows")
    out = click(x, 0, ["30 autoedit"], 34)
    m = re.search(r"autoedit frame 30: open (\d) automation 0 pattern %d target (\d+) 0" % PATTERN, out)
    check(m is not None and m.groups() == ("1", str(TWO)), "a left click there opens that row in the editor: %s" % (m and m[0]))

# B
MISC = ["4 macros open %d" % INDEX]
out = run(MISC + ["20 macros"], 24)
box = re.search(r"macros frame 20: drawn .* box ([\d.]+) ([\d.]+) ([\d.]+) ([\d.]+)", out)
check(box is not None, "the macro page is up")
x1, y1 = (int(float(box[i])) for i in (3, 4)) if box else (0, 0)
RANGE = r"  link .* -> (\w+) \S+ Volume range ([\d.]+) ([\d.]+)"


def act(x, lines, last=40):  # the last row's middle; x from the panel's right edge
    at = "move %d %d" % (x1 - x, y1 - 21)
    return {n: (a, b) for n, a, b in re.findall(RANGE, run(MISC + ["14 " + at, "18 " + at, "20 down 0"] + lines + ["36 macros"], last))}


before = {names[ONE]: ("0.200", "0.800"), names[TWO]: ("0.200", "0.800")}
got = act(340, ["24 move %d %d" % (x1 - 280, y1 - 21), "28 up 0"])
check(got.get(names[ONE]) == before[names[ONE]] and got.get(names[TWO], before[names[TWO]]) != before[names[TWO]], "dragging the second target's range changes that one alone: %s" % got)
got = act(12, ["22 up 0"])
check(got == {names[ONE]: before[names[ONE]]}, "its remove button removes it: %s" % got)

# C
scan("Channel rack", "Channel rack", ["4 selpattern %d" % PATTERN], *RACK)
scan("macro page", "###channelsettings", MISC)
scan("layer editor", "###channelsettings", [], "--chan", str(INDEX), file="layer")

print("%d failures" % failures)
sys.exit(1 if failures else 0)
