#!/usr/bin/env python3
"""Gridline - K-655: the piano roll draws only the notes in view in its lower lane and for ghost notes.

Both went through every note of the pattern and built its shapes, on screen or not. Counted, not timed: with 5,000
notes on the edited channel and 5,000 on another one, the notes drawn are the notes in view, at the start, in the
middle and at the end of the pattern, zoomed in and out, in each of the lane's eight kinds. A long note that starts
left of the view and reaches into it is drawn, in the lane and as a ghost; the lane still goes through every note
(its bars keep gliding). Usage: k655_piano_drawn_app.py <gridline-app> <project> <out dir>"""
import json
import os
import re
import shutil
import subprocess
import sys

app, song, out = sys.argv[1:4]
shutil.rmtree(out, ignore_errors=True)
os.makedirs(out + "/gridline")
os.makedirs(out + "/home")
bad = n = 0
COUNT = 5000
MARGIN = 12.0  # what may be drawn beside the view: a head's radius, a rim, a soft edge


def ok(cond, what):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what))


def notes(seed, spread):
    rows, x = [], seed
    for i in range(COUNT - 1):
        x = (x * 1103515245 + 12345) & 0x7FFFFFFF
        rows.append({"length": 20, "pitch": 40 + (i % 4) * 9 + spread * ((i % 4) * 21 - 30) + (x >> 16) % 9, "start": (i // 4) * 24, "velocity": 40 + (x >> 8) % 88})
    rows.append({"length": (COUNT // 4) * 24, "pitch": 60, "start": 1, "velocity": 100})  # through the whole pattern
    return sorted(rows, key=lambda r: (r["start"], r["pitch"]))


doc = json.load(open(song, encoding="utf-8"))
pat = doc["patterns"][0]
first, other = [str(c["id"]) for c in doc["channels"][:2]]
own, ghost = notes(7, 0), notes(99, 1)  # (the ghosts also on keys above and below the view)
pat["steps"], pat["notes"], pat["bars"] = {}, {first: own, other: ghost}, COUNT // 64 + 1
json.dump(doc, open(out + "/song.gridline.json", "w", encoding="utf-8"))
json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": "studio"}}, open(out + "/gridline/settings.json", "w", encoding="utf-8"))

END = (COUNT // 4) * 24
VIEWS = [(0.8, 0), (0.8, END // 2), (0.8, END - 600), (3.0, END // 3), (0.2, END // 4)]
script, frame, want = "5 toasts clear\n", 10, []
for zoom, tick in VIEWS:
    script += "%d pianozoom %g %d\n" % (frame, zoom, tick)
    script += "%d lane\n%d pianodrawn\n" % (frame + 4, frame + 4)
    want.append((frame + 4, "zoom %g from tick %d" % (zoom, tick)))
    frame += 6
script += "%d pianozoom 0.8 %d\n" % (frame, END // 2)
for kind, name in enumerate(["velocity", "pan", "release", "fine pitch", "mod X", "mod Y", "pressure", "timbre"]):
    script += "%d pianolane %d\n%d lane\n%d pianodrawn\n" % (frame + 1, kind, frame + 4, frame + 4)
    want.append((frame + 4, "the %s lane" % name))
    frame += 5
open(out + "/in.txt", "w", encoding="utf-8").write(script + "%d quit discard\n" % (frame + 2))
env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=out, HOME=out + "/home")
r = subprocess.run([app, out + "/song.gridline.json", "--hidden", "--no-ui-sounds", "--no-update-check", "--size", "1440x900", "--show", "piano",
                    "--dev-input", out + "/in.txt"], env=env, capture_output=True, text=True, timeout=600)
open(out + "/log.txt", "w", encoding="utf-8").write(r.stdout + r.stderr)
ok(r.returncode == 0, "the app ran")

NUM = r"(-?[0-9.]+)"
for at, what in want:
    g = re.search(r"^lane frame %d: x0 %s pxPerTick %s .* pitchY0 %s rowH %s .* grid %s %s %s %s hthumb" % ((at,) + (NUM,) * 8), r.stdout, re.M)
    d = re.search(r"^pianodrawn frame %d: lane (\d+) of (\d+) ghosts (\d+) of (\d+)" % at, r.stdout, re.M)
    ok(bool(g and d), what + ": reported")
    if not (g and d):
        continue
    x0, px, py, rh, gx0, gy0, gx1, gy1 = map(float, g.groups())
    lane, lane_all, ghosts, ghosts_all = map(int, d.groups())

    def seen(rows, more, rowed):
        c = 0
        for q in rows:
            a, b = x0 + q["start"] * px, x0 + (q["start"] + q["length"]) * px
            y = py + (127 - q["pitch"]) * rh
            c += b > gx0 - more and a < gx1 + more and (not rowed or (y + rh > gy0 - more and y < gy1 + more))
        return c

    low, high = seen(own, 0, False), seen(own, MARGIN, False)
    ok(low <= lane <= high, "%s: the lane draws the notes in view (%d drawn, %d in view, %d with the margin, %d in all)" % (what, lane, low, high, COUNT))
    low, high = seen(ghost, 0, True), seen(ghost, MARGIN, True)
    ok(low <= ghosts <= high, "%s: so do the ghost notes (%d drawn, %d in view, %d with the margin)" % (what, ghosts, low, high))
    ok(lane_all == COUNT and ghosts_all == COUNT, "%s: every note was looked at (%d, %d)" % (what, lane_all, ghosts_all))
print("%d of %d checks failed" % (bad, n) if bad else "all %d checks passed" % n)
sys.exit(1 if bad else 0)
