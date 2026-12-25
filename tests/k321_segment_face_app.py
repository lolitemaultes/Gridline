#!/usr/bin/env python3
"""Gridline - the lit face of a segmented switch (ui::Segmented) holds its letters: on the Track Receipt's file filter each
of the five faces is at least as high as its word's line, stands around it with its middle at the letters' middle (within
1 px: the Tracker layout centres by the capitals). In the Tracker and the Studio layout and in every control look. The words
are long ones ("Not measured (n)"). Fail-first in the Tracker layout, whose low strips left a face lower than its letters (their ink over its
edge at 100 %, their line over it at 125, 150 and 200 %).
And the window's footer: the words of a plain button (Close) and of the main one (Calculate) stand on one line (fail-first
in the Tracker layout: the main button's stood 1 px lower).

    python3 k321_segment_face_app.py <gridline-app> <gridline_track_receipt_fixture> <outdir>
"""
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, FIXTURE, OUT = (os.path.abspath(a) for a in sys.argv[1:4])
CASES = ([("tracker", None, s) for s in (1, 1.25, 1.5, 2)] + [("studio", None, s) for s in (1, 1.25, 1.5, 2)] +
         [("studio", look, 1) for look in ("slate", "graphite", "lumen", "hairline")])
WORDS = ("All(", "Licensed(", "Derived(", "Notmeasured(", "Missing(")


def shot(case):
    layout, look, sc = case
    tag = "%s%s_%d" % (layout, "_" + look if look else "", round(sc * 100))
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    for sub in ("home", "gridline"):
        os.makedirs(os.path.join(d, sub))
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"ui.layoutChosen": true, "ui.layout": "%s"}}\n' % layout)
    subprocess.run([FIXTURE, os.path.join(d, "proj"), "heard"], check=True, stdout=subprocess.DEVNULL)
    args = [APP, os.path.join(d, "proj", "heard.json"), "--hidden", "--no-update-check", "--no-ui-sounds", "--size",
            "%dx%d" % (round(1280 * sc), round(900 * sc)), "--ui-scale", str(sc), "--fixed-dt", "16", "--frames", "40", "--align-audit", os.path.join(d, "a.tsv"),
            "--screenshot", os.path.join(d, "x.ppm")]
    if look:
        args += ["--look", look]
    env = dict(os.environ, HOME=os.path.join(d, "home"), GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1",
               GRIDLINE_NO_NETWORK="1", GRIDLINE_TRACK_RECEIPT_DEMO="picker", SDL_AUDIODRIVER="dummy", GL_AUDIT_COVERED="1",
               GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    env.pop("GRIDLINE_PLUGIN_WINDOW_SIZE", None)
    r = subprocess.run(args, env=env, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
    return tag, sc, d, r.returncode


failures, passed = 0, 0


def ok(cond, msg):
    global failures, passed
    passed, failures = passed + (1 if cond else 0), failures + (0 if cond else 1)
    print(("ok - " if cond else "FAIL: ") + msg)


def rows(path):
    with open(path, encoding="utf-8") as f:
        return [line.split("\t") for line in f.read().splitlines()[1:]]


def check(tag, sc, d, rc):
    ok(rc == 0, "%s: the app ran (%d)" % (tag, rc))
    if rc != 0:
        return
    items = [[float(v) for v in c[1:5]] for c in rows(os.path.join(d, "a.tsv.items.tsv")) if c[0].startswith("Track Receipt")]
    texts = rows(os.path.join(d, "a.tsv.texts.tsv"))
    foot = {w: [float(v) for v in c[1:5]] for c in texts for w in ("Close", "Calculate") if c[8] == w and c[0].startswith("Track Receipt")}
    # ("Calculate" is also the name of a step at the top of the window: the last one is the button's)
    ok(len(foot) == 2 and abs(foot["Close"][1] - foot["Calculate"][1]) < 0.01,
       "%s: Close and Calculate stand on one line (%s)" % (tag, ", ".join("%s %.1f" % (w, b[1]) for w, b in foot.items())))
    # (the words stand in other places too: the filter's are the ones on the line of "All (n)")
    line = next((float(c[2]) for c in texts if c[8].startswith("All(")), -1e9)
    with open(os.path.join(d, "a.tsv"), encoding="utf-8") as f:  # the alignment audit's own rule: the ink inside the drawn face
        cut = [l.strip() for l in f if l.startswith("Track Receipt") and "\tcovered\t" in l and any("text '" + w in l for w in WORDS)]
    ok(not cut, "%s: no letter reaches over its face's edge %s" % (tag, "; ".join(cut)))
    for w in WORDS:
        t = next((c for c in texts if c[8].startswith(w) and abs(float(c[2]) - line) < 2), None)
        if t is None:
            ok(False, "%s: the filter shows %s" % (tag, w))
            continue
        x, y, tw, th = (float(v) for v in t[1:5])
        inside = [b for b in items if b[0] <= x + tw / 2 <= b[0] + b[2] and b[1] <= y + th / 2 <= b[1] + b[3]]
        if not inside:
            ok(False, "%s: %s stands on a face" % (tag, w))
            continue
        bx, by, bw, bh = min(inside, key=lambda b: b[2] * b[3])
        e = 0.01
        above, below = y - by, by + bh - (y + th)
        ok(above >= -e and below >= -e and x >= bx - e and x + tw <= bx + bw + e,
           "%s: the face of %s holds it (face %.2f high, letters %.2f; above %.2f, below %.2f)" % (tag, w, bh, th, above, below))
        ok(abs(above - below) <= 2 + e, "%s: %s stands in the middle of its face (above %.2f, below %.2f)" % (tag, w, above, below))


with ThreadPoolExecutor(2) as ex:
    for res in ex.map(shot, CASES):
        check(*res)
print("%d checks passed, %d failed" % (passed, failures))
sys.exit(1 if failures else 0)
