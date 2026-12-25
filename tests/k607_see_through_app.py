#!/usr/bin/env python3
"""Gridline - K-607: nothing behind a floating window shows inside it.

Every window the homes table names is opened in turn, in one layout, theme and scale (CMakeLists.txt registers seven). When it floats, a plain bright window is put right behind it ("layout seamprobe"), once magenta and once
green, and the two pictures are compared inside the window: a pixel that turns towards both colours lets them through
(fail-first at 125, 150 and 200 %: one or two rows under the title bar, half covered by the bar and half by the body).

    python3 k607_see_through_app.py <gridline-app> <demo song> <outdir> <studio|tracker> <dark|light> <scale>
"""
import os
import re
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, DEMO, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
LAYOUT, DARK, SCALE = sys.argv[4], sys.argv[5] == "dark", float(sys.argv[6])
PER_RUN = 8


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
    return int(head[1]), int(head[2]), data[pos:]


def run(name, script, frames, layout, dark, sc):
    d = os.path.join(OUT, name)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    shutil.copy(DEMO, os.path.join(d, "song.gridline.json"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("5 toasts clear\n" + script)
    args = [APP, os.path.join(d, "song.gridline.json"), "--layout", layout, "--hidden", "--no-update-check", "--no-ui-sounds", "--fixed-dt", "16",
            "--ui-scale", str(sc), "--size", "%dx%d" % (round(1440 * sc), round(900 * sc)), "--frames", str(frames),
            "--dev-input", os.path.join(d, "in.txt")]
    if not dark:
        args.append("--light")
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    r = subprocess.run(args, cwd=d, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, errors="replace", timeout=600)
    return d, r


def leaks(a, b, rect, sc):
    """Rows of the window (device px, from its top) with pixels that follow the colour behind, and how many."""
    w, h, m = ppm(a)
    _, _, g = ppm(b)
    x, y, ww, hh = (v * sc for v in rect)
    x0, x1, y0, y1 = max(0, int(x) + 2), min(w, int(x + ww) - 2), max(0, int(y) + 2), min(h, int(y + hh) - 2)
    r = int(14 * sc)  # the rounded corners
    out = {}
    for yy in range(y0, y1):
        in_x = r if yy < y0 + r or yy >= y1 - r else 0
        i, j = (yy * w + x0 + in_x) * 3, (yy * w + x1 - in_x) * 3
        p, q = m[i:j], g[i:j]
        if p == q:
            continue
        n = sum(1 for k in range(0, len(p), 3) if p[k] > q[k] + 2 and p[k + 2] > q[k + 2] + 2 and q[k + 1] > p[k + 1] + 2)
        if n:
            out[yy - int(y)] = n
    return out


def one(case):
    layout, dark, sc, part, names = case
    tag = "%s, %s, %d %%" % (layout, "Dark" if dark else "Light", round(sc * 100))
    script, f = "", 10
    for k, n in enumerate(names):
        script += "%d layout open %s\n%d layout where %s\n%d layout seamprobe ff00ff\n%d shot %d_m.ppm\n" % (f, n, f + 8, n, f + 8, f + 12, k)
        script += "%d layout seamprobe 00ff00\n%d shot %d_g.ppm\n%d layout seamprobe off\n%d layout close %s\n" % (f + 14, f + 18, k, f + 20, f + 20, n)
        f += 24
    d, r = run("%s_%s_%d_%d" % (layout, "dark" if dark else "light", round(sc * 100), part), script, f, layout, dark, sc)
    if r.returncode != 0:
        return [(False, "%s: the app ran (%d) %s" % (tag, r.returncode, r.stdout[-300:]))], set()
    res, floated = [], set()
    for k, n in enumerate(names):
        at = re.search(r"where %s layout \S+ drawn (\d) docked (\d)" % re.escape(n), r.stdout)
        frame = 10 + 24 * k + 8
        probe = [m for m in re.finditer(r"frame (\d+) seamprobe (\S+) (\S+) (\S+) (\S+) (\S+) (.*)", r.stdout) if frame <= int(m[1]) < frame + 6]
        # (a window that opens docked, or inside another one, has nothing behind its title bar)
        if not at or at[1] != "1" or at[2] != "0" or not probe or not probe[-1][7].endswith(n):
            continue
        floated.add(n)
        bad = leaks(os.path.join(d, "%d_m.ppm" % k), os.path.join(d, "%d_g.ppm" % k), [float(probe[-1][i]) for i in range(2, 6)], sc)
        res.append((not bad, "%s: %s hides what is behind it%s" % (tag, n.replace("###", ""), " (rows from its top: %s)" % ", ".join(
            "%d: %d px" % z for z in list(bad.items())[:6]) if bad else "")))
    shutil.rmtree(d, ignore_errors=True)
    return res, floated


_, r = run("names", "8 layout windows\n", 12, "studio", True, 1)
NAMES = list(dict.fromkeys(re.findall(r"^homewindow (.+)$", r.stdout, re.M)))
fails, total = 0, 0
print(("ok - " if NAMES else "FAIL: ") + "the homes table names %d windows" % len(NAMES))
fails += 0 if NAMES else 1
cases = [(LAYOUT, DARK, SCALE, p // PER_RUN, NAMES[p:p + PER_RUN]) for p in range(0, len(NAMES), PER_RUN)]
seen = {}
with ThreadPoolExecutor(2) as ex:
    for case, (res, floated) in zip(cases, ex.map(one, cases)):
        seen.setdefault(case[0], set()).update(floated)
        for good, msg in res:
            total += 1
            fails += 0 if good else 1
            print(("ok - " if good else "FAIL: ") + msg)
for ly in seen:  # the check found windows to look at
    good = len(seen[ly]) >= 10
    total += 1
    fails += 0 if good else 1
    print(("ok - " if good else "FAIL: ") + "%s: %d floating windows checked: %s" % (ly, len(seen[ly]), ", ".join(sorted(seen[ly]))))
print("%d checks, %d failed" % (total, fails))
sys.exit(1 if fails else 0)
