#!/usr/bin/env python3
# Gridline - K-507 (GitHub #58): the piano roll grid follows the Contrast setting (theme.contrast -1, 0, +1;
# Dark and Light; the demo song, 1440x900, Studio, the piano roll shown and the channel rack hidden).
# On one white-key row of the first bar, the step, beat and bar lines' distance from the grid well (the largest
# channel difference, in levels):
#   C-1  the beat and bar lines move away from the well at every step up of Contrast (-1 < 0 < +1);
#   C-2  the step lines never move closer, and are further at +1 than at -1;
#   C-3  no line reaches full panel contrast: each stays within a third of the way from the well to black or white
#        (whichever is farther);
#   C-4  the scanline is the grid (the well is its most common colour, step lines every 20 px).
#   python3 k507_piano_contrast_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import subprocess
import sys
from collections import Counter

app, demo, out = sys.argv[1:4]
os.makedirs(out, exist_ok=True)
fails = []
Y, X0, X1 = 650, 296, 612           # a white-key row; the first bar (grid start to its first bar line)
STEP_X, BEAT_X, BAR_X = 315, 375, 615


def check(ok, what):
    print(("ok - " if ok else "not ok - ") + what, flush=True)
    if not ok:
        fails.append(what)


def ppm(path):
    d = open(path, "rb").read()
    parts = d.split(b"\n", 3)
    w, h = map(int, parts[1].split())
    return w, h, parts[3]


meas = {}
for mode in ("dark", "light"):
    for c in (-1.0, 0.0, 1.0):
        tag = "%s_%+.0f" % (mode, c)
        cfg = os.path.join(out, "cfg_" + tag)
        os.makedirs(os.path.join(cfg, "gridline"), exist_ok=True)
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            json.dump({"format": "gridline-settings", "values": {"theme.mode": mode, "theme.contrast": c}}, f)
        env = dict(os.environ, GRIDLINE_CONFIG_HOME=cfg, HOME=cfg, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1",
                   GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1")
        shot = os.path.join(out, tag + ".ppm")
        subprocess.run([app, demo, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--layout", "studio",
                        "--frames", "30", "--show", "piano", "--hide", "rack", "--screenshot", shot],
                       env=env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=180)
        if not os.path.exists(shot):
            check(False, tag + ": the app drew a frame")
            continue
        w, h, px = ppm(shot)

        def P(x):
            o = (Y * w + x) * 3
            return tuple(px[o:o + 3])

        row = [P(x) for x in range(X0, X1)]
        well, count = Counter(row).most_common(1)[0]
        dist = lambda x: max(abs(a - b) for a, b in zip(P(x), well))
        steps_ok = all(dist(STEP_X + 20 * k) > 0 for k in range(4) if STEP_X + 20 * k != BEAT_X)
        check(count > (X1 - X0) * 0.8 and steps_ok, "C-4 %s: the grid (well %s on %d of %d pixels, step lines every 20 px)"
              % (tag, well, count, X1 - X0))
        far = max(max(well), 255 - min(well))
        meas[tag] = {"step": dist(STEP_X), "beat": dist(BEAT_X), "bar": dist(BAR_X), "limit": far / 3.0}
        print("# %s: step %d, beat %d, bar %d (limit %.0f)" % (tag, meas[tag]["step"], meas[tag]["beat"], meas[tag]["bar"], meas[tag]["limit"]))

for mode in ("dark", "light"):
    lo, mid, hi = (meas.get("%s_%+.0f" % (mode, c)) for c in (-1.0, 0.0, 1.0))
    if not (lo and mid and hi):
        check(False, mode + ": all three contrasts measured")
        continue
    for line in ("beat", "bar"):
        check(lo[line] < mid[line] < hi[line], "C-1 %s: %s lines %d < %d < %d at Contrast -1 / 0 / +1"
              % (mode, line, lo[line], mid[line], hi[line]))
    check(lo["step"] <= mid["step"] <= hi["step"] and lo["step"] < hi["step"],
          "C-2 %s: step lines %d <= %d <= %d, and further at +1" % (mode, lo["step"], mid["step"], hi["step"]))
    worst = max(m[k] for m in (lo, mid, hi) for k in ("step", "beat", "bar"))
    check(worst <= hi["limit"], "C-3 %s: the firmest line %d levels from the well (at most %.0f: a third of the way to black or white)"
          % (mode, worst, hi["limit"]))
print("1..%d" % (8 + 6))
sys.exit(1 if fails else 0)
