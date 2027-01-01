#!/usr/bin/env python3
"""Gridline - K-614: a minus sign is drawn whole at 100, 110, 125, 150, 175 and 200 %. The app draws a white "-" on black
in its four number fonts at ten sizes, each on ten rows (dev command "layout minusprobe on"), and the ink is read from the
picture. Ink: the column through the middle of the sign, added up and divided by white, is the sign's thickness in device
pixels. The same sign must have the same thickness wherever its row falls (within a fifth of a device pixel), and its
brightest row a third of white (0.4 of its thickness when it is thinner: a line between two rows cannot show more).
Then at 14 px, on ten rows: the sign after a full block (an M where the font has none) has the ink it has alone, so nothing
of a neighbour comes in from the font's texture; and a block cut by a clip rectangle shows nothing below it.
Fail-first: at 125 % the mixer's 11 px mono minus had a tenth of its ink on every second row: -1.5 dB read 1.5.

    python3 k614_minus_sign_app.py <gridline-app> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, OUT = (os.path.abspath(a) for a in sys.argv[1:3])
SIZES = (8, 9, 9.3, 10, 11, 12, 13, 14, 16, 18)
FONTS = ("mono", "mono bold", "text", "text bold")


def shot(sc):
    d = os.path.join(OUT, str(round(sc * 100)))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("5 toasts clear\n8 layout minusprobe on\n")
    args = [APP, "--hidden", "--no-update-check", "--no-ui-sounds", "--size", "%dx%d" % (round(1440 * sc), round(900 * sc)), "--ui-scale", str(sc),
            "--fixed-dt", "16", "--frames", "24", "--dev-input", os.path.join(d, "in.txt"), "--screenshot", os.path.join(d, "x.ppm")]
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    return sc, d, r.returncode


failures, passed = 0, 0


def ok(cond, msg):
    global failures, passed
    passed, failures = passed + (1 if cond else 0), failures + (0 if cond else 1)
    print(("ok - " if cond else "FAIL: ") + msg)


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


with ThreadPoolExecutor(2) as ex:
    for sc, d, rc in ex.map(shot, (1, 1.1, 1.25, 1.5, 1.75, 2)):
        ok(rc == 0, "%d %%: the app ran (%d)" % (round(sc * 100), rc))
        if rc:
            continue
        w, px = ppm(os.path.join(d, "x.ppm"))
        for s, size in enumerate(SIZES):
            for f, font in enumerate(FONTS):
                thick, peak = [], []
                for k in range(10):
                    x0, y0 = (f * 240 + k * 24 + 2) * sc, (s * 41 + k + 2) * sc
                    cols = [[px[(y * w + x) * 3] / 255 for y in range(int(y0), int(y0 + 26 * sc))] for x in range(int(x0), int(x0 + 18 * sc))]
                    best = max(cols, key=sum)
                    thick.append(sum(best)), peak.append(max(best))
                ok(max(thick) - min(thick) <= 0.2 and min(peak) >= min(0.33, max(thick) * 0.4),
                   "%d %%, %s %g px: the minus sign keeps its ink on every row (%.2f to %.2f px thick, at least %.0f %% of white)" %
                   (round(sc * 100), font, size, min(thick), max(thick), min(peak) * 100))
        for f, font in enumerate(FONTS):
            apart, over, cut = [], 0, 0
            for k in range(10):
                y = 430 + k * 41 + k * 0.1
                col = lambda x: sum(px[(yy * w + x) * 3] / 255 for yy in range(int((y - 4) * sc), int((y + 24) * sc)))
                x0 = f * 240 + 4
                alone = [col(x) for x in range(int((x0 + 60) * sc), int((x0 + 90) * sc))]
                best = max(range(len(alone)), key=lambda i: alone[i])
                run = [i for i in range(len(alone)) if alone[i] > alone[best] - 0.05]
                mid = int((x0 + 60) * sc) + run[len(run) // 2]
                apart.append(abs(col(mid - round(60 * sc)) - col(mid)))
                edge = -(-(y + 6) * sc // 1)  # (the row the clip rectangle ends in may show a part of it)
                for x in range(int((x0 + 118) * sc), int((x0 + 150) * sc)):
                    over += any(px[(yy * w + x) * 3] > 0 for yy in range(int(edge) + 1, int((y + 24) * sc)))
                    cut += px[(int((y + 5) * sc) * w + x) * 3] > 100
            ok(max(apart) <= 0.05, "%d %%, %s: beside a full block the sign has the ink it has alone (%.2f px apart at most)" % (round(sc * 100), font, max(apart)))
            ok(over == 0 and cut > 0, "%d %%, %s: the clip rectangle cuts the block (%d px over it, %d in it)" % (round(sc * 100), font, over, cut))
print("%d checks passed, %d failed" % (passed, failures))
sys.exit(1 if failures else 0)
