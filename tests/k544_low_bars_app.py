#!/usr/bin/env python3
"""Gridline - a low joined bar (ui::Segmented in the Tracker's rows): its words stand on the line of the texts beside it,
and its lit part, where the bar is too low for a gap, is as high as the bar: it ends on the bar's own edges, the same above
and below, and no letter's ink reaches over it. Every joined bar of the Channel envelope and Misc pages and
Loupe, at 100, 125, 150 and 200 % (the Track Receipt's: k321_segment_face_app). (Fail-first: the words stood 1 px higher than the button beside them at 100 %.)
And Loupe's "A: Processed", "B: Original" (and "C: Removed") are one joined bar (fail-first: single buttons).

    python3 k544_low_bars_app.py <gridline-app> <song.gridline.json> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, SONG, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
VIEWS = {
    "envelope": ([SONG], "10 plugwin inst 3 gl.synth\n12 plugwin tab 2\n"),
    "misc": ([SONG], "10 plugwin inst 3 gl.synth\n12 plugwin tab 1\n"),
    "loupe": (["--plugin", "gl.edison"], "5 toasts clear\n10 loupe tool 7\n"),
}
CASES = [(v, s) for v in VIEWS for s in (1, 1.25, 1.5, 2)]
BESIDE = {"envelope": ("Volume", "FLtiming"), "misc": ("Poly", "Porta")}  # a bar's word, a button's of the same height
passed = failed = 0


def ok(cond, msg):
    global passed, failed
    passed, failed = passed + bool(cond), failed + (not cond)
    print(("ok - " if cond else "FAIL: ") + msg)


def shot(case):
    view, sc = case
    d = os.path.join(OUT, "%s_%d" % (view, round(sc * 100)))
    shutil.rmtree(d, ignore_errors=True)
    for sub in ("home", "gridline"):
        os.makedirs(os.path.join(d, sub))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layoutDev": true, "ui.layout": "tracker"}}\n')
    args, script = VIEWS[view]
    args = list(args)
    if args[0] == SONG:
        args[0] = shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write(script)
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_EDISON_DEMO="1", SDL_AUDIODRIVER="dummy", GL_AUDIT_COVERED="1", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)
    r = subprocess.run([APP, *args, "--hidden", "--no-update-check", "--no-ui-sounds", "--fixed-dt", "16", "--ui-scale", str(sc), "--size",
                        "%dx%d" % (round(1440 * sc), round(900 * sc)), "--frames", "60", "--dev-input", os.path.join(d, "in.txt"), "--align-audit",
                        os.path.join(d, "a.tsv"), "--screenshot", os.path.join(d, "x.ppm")],
                       env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    return view, sc, d, r.returncode


def rows(path):
    with open(path, encoding="utf-8") as f:
        return [line.split("\t") for line in f.read().splitlines()[1:]]


def check(view, sc, d, rc):
    tag = "%s %d %%" % (view, round(sc * 100))
    ok(rc == 0, "%s: the app ran (%d)" % (tag, rc))
    if rc:
        return 0
    num = lambda c: [float(v) for v in c[1:5]]
    texts = [(c[0], num(c), c[8]) for c in rows(os.path.join(d, "a.tsv.texts.tsv"))]
    items = [(c[0], num(c)) for c in rows(os.path.join(d, "a.tsv.items.tsv"))]
    bars = [(c[0], num(c)) for c in rows(os.path.join(d, "a.tsv.tracks.tsv"))]
    ok(bars, "%s: joined bars are on the page (%d)" % (tag, len(bars)))
    low = 0
    for win, (x, y, w, h) in bars:
        faces = [b for n, b in items if n == win and b[0] >= x - 0.1 and b[0] + b[2] <= x + w + 0.1 and b[1] >= y - 0.1 and b[1] + b[3] <= y + h + 0.1 and b[2] < w - 1]
        gaps = [(b[1] - y, y + h - b[1] - b[3]) for b in faces]
        ok(all(abs(a - b) <= 0.11 for a, b in gaps), "%s: the lit part of the bar at %.0f, %.0f stands the same from its top and bottom %s" % (tag, x, y, sorted(set(gaps))[:3]))
        low += any(a < 1.5 for a, _ in gaps)
    with open(os.path.join(d, "a.tsv"), encoding="utf-8") as f:
        def inbar(c):  # (window, rule, px, "x,y wxh")
            tx, ty = (float(v) for v in c[3].split(" ")[0].split(","))
            return any(c[0] == n and x <= tx <= x + w and y - 3 <= ty <= y + h for n, (x, y, w, h) in bars)
        cut = [l.strip() for l in f if "\tcovered\t" in l and inbar(l.split("\t"))]
    ok(not cut, "%s: no letter reaches over a lit part %s" % (tag, "; ".join(cut[:3])))
    if view in BESIDE:
        # how far below its box's top the word stands (between whole scales the two boxes may start on different halves
        # of a screen row, and each word stands on a whole one: half a row between them)
        def depth(word, boxes):
            return next((t[1][1] - b[1] for t in texts if t[2] == word for n, b in boxes if n == t[0] and b[0] <= t[1][0] and t[1][0] + t[1][2] <= b[0] + b[2]
                         and b[1] - 0.1 <= t[1][1] and t[1][1] + t[1][3] <= b[1] + b[3] + 0.1), None)
        p, q = depth(BESIDE[view][0], bars), depth(BESIDE[view][1], items)
        ok(p is not None and q is not None and abs(p - q) < (0.01 if sc in (1, 2) else 0.5 / sc + 0.01), "%s: %s stands as low in its bar as %s in its button (%s, %s)" % (tag, *BESIDE[view], p, q))
    if view == "loupe":
        words = [next((t for t in texts if t[2] == w), None) for w in ("A:Processed", "B:Original")]
        one = all(words) and any(all(n == t[0] and x <= t[1][0] and t[1][0] + t[1][2] <= x + w and y - 1 <= t[1][1] + t[1][3] / 2 <= y + h for t in words)
                                 for n, (x, y, w, h) in bars)
        ok(one, "%s: A: Processed and B: Original are one joined bar" % tag)
    return low


with ThreadPoolExecutor(2) as ex:
    lows = sum(check(*r) for r in ex.map(shot, CASES))
ok(lows > 0, "some of the bars are low ones (%d)" % lows)
print("%d checks passed, %d failed" % (passed, failed))
sys.exit(1 if failed else 0)
