#!/usr/bin/env python3
"""Gridline - the Mixer's inspector beside Compact strips, at 100, 125, 150 and 200 %: the Arm button, the Monitor strip, the
polarity button, the clip box and the role ("Insert 1") all end on one edge, and the latency line stays inside it.
Fail-first: Arm ended 4 px before that edge, the Monitor strip 2 px and the polarity button 4 px after it.

    python3 k596_inspector_edges_app.py <gridline-app> <demo song> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, DEMO, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
SCRIPT = "5 toasts clear\n10 move 231 95\n14 down 0\n15 up 0\n26 move 700 20\n"


def shot(sc):
    d = os.path.join(OUT, str(round(sc * 100)))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "home"))
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write(SCRIPT)
    shutil.copy(DEMO, os.path.join(d, "song.gridline.json"))
    args = [APP, os.path.join(d, "song.gridline.json"), "--show", "mixer", "--hidden", "--no-update-check", "--no-ui-sounds", "--size",
            "%dx%d" % (round(1440 * sc), round(900 * sc)), "--ui-scale", str(sc), "--fixed-dt", "16", "--frames", "50", "--dev-input",
            os.path.join(d, "in.txt"), "--screenshot", os.path.join(d, "x.ppm"), "--align-audit", os.path.join(d, "a.tsv")]
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    os.remove(os.path.join(d, "x.ppm"))
    return "%d %%" % round(sc * 100), d, r.returncode


failures, passed = 0, 0


def ok(cond, msg):
    global failures, passed
    passed, failures = passed + (1 if cond else 0), failures + (0 if cond else 1)
    print(("ok - " if cond else "FAIL: ") + msg)


def rows(path):
    with open(path, encoding="utf-8") as f:
        return [line.split("\t") for line in f.read().splitlines()[1:]]


def check(tag, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (tag, rc))
    if rc != 0:
        return
    items = [[float(v) for v in c[1:5]] for c in rows(os.path.join(d, "a.tsv.items.tsv")) if c[0].startswith("Mixer")]
    texts = [(c[8], [float(v) for v in c[1:5]]) for c in rows(os.path.join(d, "a.tsv.texts.tsv")) if c[0].startswith("Mixer")]
    right = {}
    role = next((b for t, b in texts if t == "Insert1"), None)
    ok(role is not None, "%s: the inspector shows its track's role" % tag)
    if role is None:
        return
    edge = role[0] + role[2]

    def item_at(word, x_from):
        b = next((b for t, b in texts if t == word and b[0] >= x_from), None)
        if b is None:
            return None
        x, y = b[0] + b[2] / 2, b[1] + b[3] / 2
        hit = [i for i in items if i[0] <= x <= i[0] + i[2] and i[1] <= y <= i[1] + i[3]]
        return min(hit, key=lambda i: i[2] * i[3]) if hit else None

    x_from = edge - 170
    for name, word, extra in (("Arm", "Arm", 0), ("the Monitor strip", "Off", 2), ("the polarity button", "\u00d8", 0)):  # (a strip's rim: 2 px)
        b = item_at(word, x_from)
        ok(b is not None, "%s: %s is there" % (tag, name))
        if b:
            right[name] = b[0] + b[2] + extra
    clip = [i for i in items if i[0] >= x_from and abs(i[2] - 12) < 0.6 and abs(i[3] - 8) < 0.6]
    ok(len(clip) == 1, "%s: the clip box is there" % tag)
    if clip:
        right["the clip box"] = clip[0][0] + clip[0][2]
    for name, x in right.items():
        ok(abs(x - edge) <= 0.6, "%s: %s ends on the panel's right edge (off by %.1f)" % (tag, name, x - edge))
    # an effect's latency in its slot: its icon ends 20 px into the bar
    slot = next((b for t, b in texts if t.endswith("ms") and t[0].isdigit() and b[0] >= x_from), None)
    bar = [i for i in items if slot and i[0] <= slot[0] and i[0] + i[2] >= slot[0] + slot[2] and i[1] <= slot[1] + 5 <= i[1] + i[3]]
    gap = slot[0] - min(bar, key=lambda i: i[2] * i[3])[0] - 20 if bar else -99
    ok(gap >= 3.9, "%s: a slot's latency stands clear of the effect's icon (%.1f px)" % (tag, gap))
    lat = next((b for t, b in texts if t.startswith("Latency") and "CPU" in t), None)
    ok(lat is not None and lat[0] + lat[2] <= edge + 0.6, "%s: the latency line stays inside it (%s)" % (tag, "%.1f" % (lat[0] + lat[2] - edge) if lat else "missing"))


with ThreadPoolExecutor(2) as ex:
    for res in ex.map(shot, (1, 1.25, 1.5, 2)):
        check(*res)
print("%d checks passed, %d failed" % (passed, failures))
sys.exit(1 if failures else 0)
