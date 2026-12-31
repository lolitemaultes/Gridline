#!/usr/bin/env python3
"""Gridline - K-582: what lies behind a floating window does not change the rows around the lower edge of its title bar.

Each window is drawn twice, over an empty project and over a full one, in Dark and Light at 100, 125, 150 and 200 %: from
the title's first row to under the bar every pixel row must be the same in both (fail-first at 125, 150 and 200 %: the bar
and the body met between two pixels, and that row let the panels behind through).

    python3 k582_title_seam_app.py <gridline-app> <demo song> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, DEMO, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
WINDOWS = {"info": "Project info", "about": "About Gridline", "groove": "Groove editor"}


def ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    head, pos = [], 0
    while len(head) < 4:
        end = pos
        while data[end] not in b" \t\r\n":
            end += 1
        head.append(data[pos:end])
        pos = end + 1
    return int(head[1]), data[pos:]


def shot(show, dark, sc, full):
    d = os.path.join(OUT, "%s_%s_%d_%d" % (show, "dark" if dark else "light", round(sc * 100), full))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("6 toasts clear\n")
    args = [APP]
    if full:
        shutil.copy(DEMO, os.path.join(d, "song.gridline.json"))
        args.append(os.path.join(d, "song.gridline.json"))
    args += ["--show", show, "--hidden", "--no-update-check", "--no-ui-sounds", "--size", "%dx%d" % (round(1440 * sc), round(900 * sc)),
             "--ui-scale", str(sc), "--frames", "30", "--dev-input", os.path.join(d, "in.txt"), "--screenshot", os.path.join(d, "x.ppm"),
             "--align-audit", os.path.join(d, "a.tsv")]
    if not dark:
        args.append("--light")
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    if r.returncode != 0:
        return None
    w, px = ppm(os.path.join(d, "x.ppm"))
    os.remove(os.path.join(d, "x.ppm"))
    with open(os.path.join(d, "a.tsv.texts.tsv"), encoding="utf-8") as f:
        rows = [line.split("\t") for line in f.read().splitlines()[1:]]
    own = [[float(v) for v in c[1:5]] for c in rows if c[0].endswith("###" + WINDOWS[show])]
    return (w, px, own) if own else None


def one(case):
    show, dark, sc = case
    name = "%s, %s, %d %%" % (WINDOWS[show], "Dark" if dark else "Light", round(sc * 100))
    a, b = shot(show, dark, sc, False), shot(show, dark, sc, True)
    if not a or not b:
        return False, name + ": the window was not drawn"
    title = min(a[2], key=lambda t: t[1])
    if title != min(b[2], key=lambda t: t[1]):
        return False, name + ": the window stands elsewhere over the full project"
    x0, x1 = int((min(t[0] for t in a[2]) + 4) * sc), int((max(t[0] + t[2] for t in a[2]) - 4) * sc)
    y0, y1 = int((title[1] - 3) * sc), int((title[1] + title[3] + 14) * sc)
    bad = []
    for y in range(y0, y1):
        i, j = (y * a[0] + x0) * 3, (y * a[0] + x1) * 3
        other = sum(1 for p, q in zip(a[1][i:j], b[1][i:j]) if abs(p - q) > 2)
        if other > (j - i) // 50:  # (the title itself and what stands under it are the same in both)
            bad.append(y)
    return not bad, name + ": rows %d to %d hide what is behind%s" % (y0, y1, " (not %s)" % bad if bad else "")


fails = total = 0
with ThreadPoolExecutor(2) as ex:
    for good, msg in ex.map(one, [(s, d, sc) for s in WINDOWS for d in (True, False) for sc in (1, 1.25, 1.5, 2)]):
        total += 1
        fails += 0 if good else 1
        print(("ok - " if good else "FAIL: ") + msg)
print("%d checks, %d failed" % (total, fails))
sys.exit(1 if fails else 0)
