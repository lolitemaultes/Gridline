#!/usr/bin/env python3
"""Gridline - two faults of shared parts that only pixels show, in Dark and Light at 100, 125, 150 and 200 %.

K-588, on the Track scopes: a stereo meter's two bars are equally wide (fail-first at 100 %: 5 and 6 px, one edge fell
between two pixels), and nothing dark stands in the top corners of their wells (fail-first in Light at every scale).
On the master strip of a wide Mixer (Compact, about 78 px, so it shows its scale: K-629 leaves it out below 76): a narrow well (the fader's groove, the meter) keeps its side shade down to its lower corners
(fail-first since K-570 (e) at every scale: the shade ended 4 px higher and left a bright bulb there).
K-589, on the browser's search field: while it is empty and has the focus, the text cursor stands clear of the hint's first
letter (fail-first at every scale: it was drawn on it).

    python3 k588_meter_hint_app.py <gridline-app> <demo song> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, DEMO, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
SCRIPT = "5 toasts clear\n10 layout open Track scopes\n12 parts Track scopes resize 520 260\n40 move 80 94\n42 down 0\n43 up 0\n"


def shot(case):
    dark, sc = case
    d = os.path.join(OUT, "%s_%d" % ("dark" if dark else "light", round(sc * 100)))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write(SCRIPT)
    shutil.copy(DEMO, os.path.join(d, "song.gridline.json"))
    args = [APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-update-check", "--no-ui-sounds", "--size",
            "%dx%d" % (round(1440 * sc), round(900 * sc)), "--ui-scale", str(sc), "--fixed-dt", "16", "--frames", "62", "--dev-input",
            os.path.join(d, "in.txt"), "--screenshot", os.path.join(d, "x.ppm"), "--align-audit", os.path.join(d, "a.tsv")]
    if not dark:
        args.append("--light")
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    # the wide Mixer: its own run, its own settings
    m = os.path.join(d, "mixer")
    os.makedirs(os.path.join(m, "gridline"))
    with open(os.path.join(m, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.mixerLayout": 0}}')
    with open(os.path.join(m, "in.txt"), "w") as f:
        f.write("5 toasts clear\n")
    margs = [a.replace(os.path.join(d, "in.txt"), os.path.join(m, "in.txt")).replace(os.path.join(d, "x.ppm"), os.path.join(m, "x.ppm"))
             .replace(os.path.join(d, "a.tsv"), os.path.join(m, "a.tsv")) for a in args] + ["--show", "mixer"]
    rm = subprocess.run(margs, env=dict(env, GRIDLINE_CONFIG_HOME=m), stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    return "%s %d %%" % ("Dark" if dark else "Light", round(sc * 100)), dark, sc, d, r.returncode or rm.returncode


failures, passed = 0, 0


def ok(cond, msg):
    global failures, passed
    passed, failures = passed + (1 if cond else 0), failures + (0 if cond else 1)
    print(("ok - " if cond else "FAIL: ") + msg)


def check(tag, dark, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (tag, rc))
    if rc != 0:
        return

    def picture(folder):
        with open(os.path.join(folder, "x.ppm"), "rb") as f:
            data = f.read()
        os.remove(os.path.join(folder, "x.ppm"))
        head = data.split(None, 4)
        w, px = int(head[1]), data[len(data) - int(head[1]) * int(head[2]) * 3:]
        return lambda x, y: tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])

    def texts(folder):
        with open(os.path.join(folder, "a.tsv.texts.tsv"), encoding="utf-8") as f:
            return [line.split("\t") for line in f.read().splitlines()[1:]]

    at = picture(d)
    diff = lambda a, b: max(abs(p - q) for p, q in zip(a, b))
    lum = lambda c: sum(c) / 3.0
    rows = texts(d)
    # the bars of the first six meters, two each, found in the picture: runs of columns in the first bar's colour
    labels = [(float(c[1]), float(c[2])) for c in rows if "Track scopes" in c[0] and c[8][:1] in ("M", "1", "2", "3", "4", "5")]
    ok(len(labels) >= 2, "%s: the Track scopes show their meters (%d)" % (tag, len(labels)))
    if not labels:
        return
    x0, y = int((min(labels)[0] - 4) * sc), int((labels[0][1] - 60) * sc)
    ground = at(x0, y)
    first = next((x for x in range(x0, x0 + int(12 * sc)) if diff(at(x, y), ground) > 3), x0)
    fill = at(first + int(2.5 * sc), y)  # the middle of the first bar (its well's edges are soft)
    bars6, start = [], None
    for x in range(first, first + int(125 * sc)):
        on = diff(at(x, y), fill) <= 2
        if on and start is None:
            start = x
        if not on and start is not None:
            bars6.append((start, x))
            start = None
    ok(len(bars6) >= 12, "%s: six meters stand there (%d bars)" % (tag, len(bars6)))
    widths, dark_px, uneven = [], [], []
    for k in range(0, min(12, len(bars6) - 1), 2):
        runs = bars6[k:k + 2]
        widths.append([b - a for a, b in runs])
        # the wells' top: the first row that is not ground, going up from the middle
        for a, b in runs:
            mid, top = (a + b) // 2, y
            while top > 0 and diff(at(mid, top - 1), ground) > 3:
                top -= 1
            e = max(1, (int(5 * sc) - (b - a)) // 2)  # out to the well's edge
            box = [[at(x, yy) for x in range(a - e, b + e)] for yy in range(top, top + int(5 * sc))]
            if not dark:
                dark_px.append(min(lum(c) for r in box for c in r) - lum(ground))
            uneven.append(max(diff(p, q) for r in box for p, q in zip(r, reversed(r))))
    ok(len(widths) == 6 and all(len(r) == 2 and r[0] == r[1] for r in widths), "%s: a meter's two bars are equally wide (%s)" % (tag, widths))
    ok(bool(uneven) and max(uneven) <= 8, "%s: a well's two top corners are alike (off by %s)" % (tag, max(uneven) if uneven else "?"))
    if not dark:
        ok(bool(dark_px) and min(dark_px) > -50, "%s: nothing dark in a well's top corners (%d against the ground)" % (tag, min(dark_px) if dark_px else 0))
    # narrow wells end without a bulb: a side column keeps its colour until 2 px above the well's last row
    db = next(((float(c[1]), float(c[2])) for c in texts(os.path.join(d, "mixer")) if c[0].startswith("Mixer") and c[8] == "-48"), None)
    ok(db is not None, "%s: the master strip shows its scale" % tag)
    rack, at = at, picture(os.path.join(d, "mixer"))
    for name, a, b in (("the fader's groove", -34, -24), ("the meter", -16, -6)) if db else ():
        xs, y0 = range(int((db[0] + a) * sc), int((db[0] + b) * sc)), int((db[1] + 14) * sc)
        ground = at(int((db[0] - 21) * sc), y0)
        cols = [x for x in xs if diff(at(x, y0), ground) > 3]
        end = max([yy for yy in range(y0, y0 + int(45 * sc)) if any(diff(at(x, yy), ground) > 3 for x in cols)] or [y0])
        plain = [x for x in cols if all(diff(at(x, y0 + k), at(x, y0)) <= 1 for k in range(int(10 * sc)))]  # (not the segments')
        off = max([diff(at(x, yy), at(x, y0)) for x in plain for yy in range(y0, end - int(round(2 * sc)) + 1)] or [255])
        ok(len(plain) >= 2 and end - y0 >= 10 * sc and off <= 6, "%s: %s keeps its shape down to its end (%d columns, off by %d)" % (tag, name, len(plain), off))
        if name == "the meter":
            ok(len(cols) - len(plain) >= 0.4 * len(cols), "%s: its bars take at least two fifths of their wells, soft edges included (%d of %d columns)" % (tag, len(cols) - len(plain), len(cols)))
    # the Master's "+6": at least 3 screen px of air to the well's top edge at every scale (fail-first: 1 or 2), and it stands at its tick
    six = next(((float(c[1]), float(c[2])) for c in texts(os.path.join(d, "mixer")) if c[0].startswith("Mixer") and c[8] == "+6"), None)
    ok(six is not None, "%s: the scale starts with +6" % tag)
    if six:
        xs, mid = range(int(six[0] * sc), int((six[0] + 11) * sc)), int((six[1] + 5) * sc)
        well = at(int((six[0] + 13) * sc), mid)
        edge = next((yy for yy in range(mid, mid - int(14 * sc), -1) if diff(at(int((six[0] + 6) * sc), yy), well) > 3 and diff(at(int((six[0] + 13) * sc), yy), well) > 3), 0)
        ink = [yy for yy in range(edge + 1 + round(sc), mid + int(7 * sc)) if any(diff(at(x, yy), well) > 40 for x in xs)]
        tick = [yy for yy in range(edge + 1, mid + int(7 * sc)) if diff(at(int((six[0] - 4) * sc), yy), well) > 40]
        air = (ink[0] - edge - 1) / sc if ink else 0
        off = abs((ink[0] + ink[-1]) - (tick[0] + tick[-1])) / 2.0 / sc if ink and tick else 99
        ok(round(air * sc) >= 3 and air <= 4, "%s: +6 has %d screen px of air under the well's edge (%.1f px)" % (tag, round(air * sc), air))
        ok(off <= 1.5, "%s: +6 stands at its tick (off by %.1f px)" % (tag, off))
    at = rack
    # the search field: a column of one strong colour over the letter's whole height is the cursor
    hint = next((c for c in rows if c[8] == "Search" and float(c[2]) < 110), None)
    ok(hint is not None, "%s: the search field shows its hint" % tag)
    if hint is None:
        return
    hx, hy, hh = float(hint[1]), float(hint[2]), float(hint[4])
    ys = range(int((hy + 2) * sc), int((hy + hh - 2) * sc))
    fill = at(int((hx + float(hint[3]) + 8) * sc), int((hy + hh / 2) * sc))
    cols = range(int((hx - 6) * sc), int((hx + 6) * sc))
    bars = [x for x in cols if all(diff(at(x, yy), fill) > 60 for yy in ys)]
    ok(bool(bars), "%s: the text cursor is drawn" % tag)
    if bars:
        # (at 150 and 200 % the cursor's own soft edge takes one more column)
        nxt = [max(diff(at(bars[-1] + k, yy), fill) for yy in ys) for k in range(1, 2 + (1 if sc >= 1.5 else 0))]
        ok(min(nxt) <= 12, "%s: the hint's first letter is clear of the text cursor (columns beside it off by %s)" % (tag, nxt))


with ThreadPoolExecutor(2) as ex:
    for res in ex.map(shot, [(d, s) for s in (1, 1.25, 1.5, 2) for d in (True, False)]):
        check(*res)
print("%d checks passed, %d failed" % (passed, failures))
sys.exit(1 if failures else 0)
