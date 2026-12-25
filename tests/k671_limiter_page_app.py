#!/usr/bin/env python3
"""Gridline - K-671: the Limiter's Limit | Comp switch. It stood between the titles of the other sections, 4 px over the
knobs and at none of their columns; the Knee knob was smaller than its neighbours and its name stood higher.

On both pages, from the editor's own geometry trace: the switch stands clear of every knob, name and value and on the
row of the Curve fields, its two halves are the two middle knob columns, all knobs of the card have one size and one
row, and the 0.2 dB safety's pair is centred on the knobs' row.

    python3 k671_limiter_page_app.py <gridline-app> <outdir>
"""
import os
import re
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
bad = 0


def check(ok, what):
    global bad
    bad += not ok
    print(("ok - " if ok else "FAIL: ") + what)


def geometry(page):
    """(kind, name) -> its rects (x0, y0, x1, y1) in design px, as drawn in the last frame."""
    d = os.path.join(OUT, page)
    os.makedirs(os.path.join(d, "gridline"))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true}}\n')
    keys = os.path.join(d, "keys.txt")
    with open(keys, "w") as f:
        f.write(("20 atparam 19 62 0\n22 down 0\n23 up 0\n" if page == "Comp" else "") + "30 move 10 10\n50 quit discard\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_EDITOR_GEO="1", GRIDLINE_CONFIG_HOME=d, HOME=d)
    r = subprocess.run([APP, "--hidden", "--no-ui-sounds", "--no-update-check", "--plugin", "gl.limiter", "--size", "1440x900", "--frames", "60",
                        "--dev-input", keys], env=env, capture_output=True, text=True, timeout=240, stdin=subprocess.DEVNULL)
    check(r.returncode == 0, "%s: the app ran (%d)" % (page, r.returncode))
    last = r.stderr.rsplit("editorgeo canvas canvas", 1)[-1]
    geo = {}
    for m in re.finditer(r"^editorgeo (\S+) (.+?) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+) (-?[\d.]+)$", last, re.M):
        geo.setdefault((m[1], m[2]), []).append(tuple(map(float, m.groups()[2:])))
    return geo


def gap(a, b):
    """The free space between two rects (0 when they touch or overlap)."""
    return max(b[0] - a[2], a[0] - b[2], b[1] - a[3], a[1] - b[3], 0)


shutil.rmtree(OUT, ignore_errors=True)
for page, mine in (("Limit", ["Ceiling"]), ("Comp", ["Threshold", "Shape", "Ratio", "Knee"])):
    g = geometry(page)
    halves = sorted(g.get(("btn", "page"), []))
    curves = [r for (k, n), v in g.items() if n == "Curve" for r in v]
    knobs = {n: v for (k, n), v in g.items() if k == "knob" and n != "speed"}
    cells = [r for (k, n), v in g.items() if k == "cell" for r in v]
    if len(halves) != 2 or not curves or any(n not in knobs for n in mine):
        check(False, "%s: the switch, the Curve fields and %s are drawn (%s)" % (page, ", ".join(mine), sorted(g)))
        continue
    switch = (halves[0][0], halves[0][1], halves[1][2], halves[1][3])
    near = min(gap(switch, r) for r in cells)
    check(switch[1] >= max(r[3] for r in cells) + 4 or near >= 8, "%s: the switch stands clear of the knobs, their names and values (%.1f px)" % (page, near))
    check((switch[1], switch[3]) == (curves[0][1], curves[0][3]), "%s: it is on the row of the Curve fields (%s, %s)" % (page, switch, curves[0]))
    flat = [r for v in knobs.values() for r in v]
    check(len({(r[1], r[3]) for r in flat}) == 1, "%s: the card's knobs have one size and one row (%s)" % (page, sorted({(r[1], r[3]) for r in flat})))
    centres = sorted((r[0] + r[2]) / 2 for n in mine for r in knobs[n] if n != "Threshold" or r[0] < switch[2])
    if page == "Comp":
        want = centres[1:3]
        check([(h[0] + h[2]) / 2 for h in halves] == want, "Comp: its halves are the two middle columns (%s, %s)" % (halves, want))
    else:
        pair = g.get(("btn", "safety"), [(0, 0, 0, 0)])[0]
        knob = knobs["Ceiling"][0]
        check(pair[1] + pair[3] == knob[1] + knob[3], "Limit: the safety's pair is centred on the knobs' row (%s, %s)" % (pair, knob))
        check((pair[0] + pair[2]) / 2 + centres[0] == switch[0] + switch[2], "Limit: Ceiling and the safety are as far left as right of the switch's middle")
print("%d failures" % bad)
sys.exit(1 if bad else 0)
