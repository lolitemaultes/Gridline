#!/usr/bin/env python3
# Gridline - K-644 (the user's yes, 12-24): in the Mixer's equalizer every band's mark stands on the curve, at most 0.5 px
# off, and the area between the curve and 0 dB is even. Measured in the app's own frames: narrowest and widest inspector,
# Dark, Light and both High contrast themes, 100% and 200%; bands near each other, at the ends of the scale and of the gain,
# switched off (gain 0) and with nothing on at all.
#   python3 -I k644_eq_curve_app.py <gridline-app> <song> <out dir>
import cmath
import json
import math
import os
import shutil
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

APP, SONG, OUT = sys.argv[1:4]
failures, passed = 0, 0
COLOURS = ((0xFF, 0xBE, 0x5D), (0x7A, 0xE4, 0xA3), (0x80, 0xAC, 0xFF))
CASES = {  # gain, frequency, q
    "smile": ((9, 150, .7), (-6, 1000, .7), (8, 5000, .7)),
    "frown": ((-10, 150, .7), (6, 1000, .7), (-9, 5000, .7)),
    "near": ((12, 700, .7), (-9, 1000, .7), (10, 1500, .7)),
    "most": ((18, 200, .7), (18, 1000, .7), (18, 6000, .7)),
    "least": ((-18, 200, .7), (-18, 1000, .7), (-18, 6000, .7)),
    "ends": ((9, 20, .7), (5, 1000, .7), (-9, 20000, .7)),
    "one off": ((12, 200, .7), (0, 1000, .7), (0, 9000, .7)),
    "flat": ((0, 150, .7), (0, 1000, .7), (0, 5000, .7)),
}


def ok(cond, msg):
    global failures, passed
    if cond:
        passed += 1
    else:
        failures += 1
        print("not ok - " + msg, flush=True)


def gain(bands, hz):
    """The three bands' gain in dB at `hz`, worked out on its own: a low shelf, a peak and a high shelf (the usual digital
    filter designs with a bandwidth) at 48 kHz."""
    total = 0.0
    for kind, (g, f, q) in enumerate(bands):
        if not g:
            continue
        a, w = 10 ** (g / 40), 2 * math.pi * f / 48000
        c, al = math.cos(w), math.sin(w) / (2 * q)
        if kind == 1:
            num, den = (1 + al * a, -2 * c, 1 - al * a), (1 + al / a, -2 * c, 1 - al / a)
        else:
            c, r = c if kind == 0 else -c, 2 * math.sqrt(a) * al  # (the high shelf is the low one mirrored)
            sign = 1 if kind == 0 else -1
            num = (a * (a + 1 - (a - 1) * c + r), sign * 2 * a * (a - 1 - (a + 1) * c), a * (a + 1 - (a - 1) * c - r))
            den = (a + 1 + (a - 1) * c + r, sign * -2 * (a - 1 + (a + 1) * c), a + 1 + (a - 1) * c - r)
        z = cmath.exp(-2j * math.pi * hz / 48000)
        total += 20 * math.log10(abs((num[0] + num[1] * z + num[2] * z * z) / (den[0] + den[1] * z + den[2] * z * z)))
    return total


def shoot(job):
    case, theme, scale, width = job
    d = os.path.join(OUT, "%s_%s_%d_%d" % (case.replace(" ", ""), theme, scale, width))
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "gridline"))
    with open(SONG, encoding="utf-8") as f:
        song = json.load(f)
    while len(song["mixer"]) < 40:  # (with room to spare beside the strips the inspector is wider)
        track = {k: v for k, v in song["mixer"][1].items() if k in ("name", "color")}
        song["mixer"].append(dict(track, id=song["nextId"]))
        song["nextId"] += 1
    song["mixer"][1]["eq"] = [{"gain": g, "freq": f, "q": q} for g, f, q in CASES[case]]
    with open(os.path.join(d, "song.gridline.json"), "w", encoding="utf-8") as f:
        json.dump(song, f)
    fold = {"ui.mixer.fold." + s: 1 for s in ("effects", "sends", "strip")}
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.stage.welcomed": True, "ui.mixerInspectorW.compact": width,
                                                             "ui.mixer.fold.eq": 0, "theme.mode": theme, **fold}}, f)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("20 toasts clear\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d)
    shot, tree = os.path.join(d, "frame.ppm"), os.path.join(d, "tree.tsv")
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--scale", str(scale),
                        "--show", "mixer", "--mixer-view", "compact,sel1-1", "--frames", "30", "--dev-input", os.path.join(d, "in.txt"), "--a11y-dump", tree,
                        "--screenshot", shot], env=env, capture_output=True, text=True, timeout=240)
    return r.returncode, shot, tree


def measure(job, done):
    case, theme, scale, width = job
    who, (code, shot, tree) = "%s, %s, %d%%, %d px" % (case, theme, scale * 100, width), done
    if code or not os.path.exists(shot):
        ok(False, "%s: the app ran (%s)" % (who, code))
        return
    rects = {}
    with open(tree, encoding="utf-8") as f:
        for line in f:
            c = line.rstrip("\n").split("\t")
            if not line.startswith("#") and len(c) >= 8:
                rects[c[1]] = [float(v) for v in c[-1].split(",")]
    with open(shot, "rb") as f:
        _, size, _, px = f.read().split(b"\n", 3)
    os.remove(shot)
    w = int(size.split()[0])
    head, slider = rects.get("mixer/inspector/eq/header"), rects.get("mixer/inspector/eq/band[#band:1]/gain")
    if not (head and slider):
        ok(False, who + ": the equalizer is shown")
        return
    # the graph: from the section's left edge to 8 px before the first slider's column (its button starts 2 px in it)
    x0, y0, x1, y1 = head[0], slider[1], slider[0] - 2 - 8, slider[3]
    at = lambda x, y: px[(y * w + x) * 3:(y * w + x) * 3 + 3]
    diff = lambda a, b: sum(abs(p - q) for p, q in zip(a, b))
    top, bottom, mid = int(y0 * scale) + scale + 1, int(y1 * scale) - scale - 1, (y0 + y1) * 0.5 * scale

    def line(x):  # the curve's middle in the pixel column x: the strongest run of its colour
        col = [at(x, y) for y in range(top, bottom)]
        want = max(col, key=lambda c: diff(c, field))
        full = max(1, diff(want, field))
        best, span = max((diff(c, field), i) for i, c in enumerate(col))
        lo, hi = max(0, span - 2 * scale - 1), min(len(col), span + 2 * scale + 2)
        weight = [max(0.0, diff(c, field) / full - 0.35) for c in col[lo:hi]]
        return top + lo + sum(v * (i + 0.5) for i, v in enumerate(weight)) / max(1e-6, sum(weight))

    field = at(int((x0 + x1) * 0.5 * scale) + 3, top + 1)
    ok((sum(field) > 384) == ("light" in theme) and ("high" not in theme or field in (b"\0\0\0", b"\xff\xff\xff")), "%s: in that theme (%s)" % (who, field.hex()))
    n = max(16, int((x1 - x0) / 3))
    pts = [mid - max(-18, min(18, gain(CASES[case], 20 * 1000 ** (i / n)))) / 18 * ((y1 - y0) / 2 - 4) * scale for i in range(n + 1)]

    def curve(x):  # the line through a point every 3 px
        t = min(n - 1e-6, max(0, (x / scale - x0) / (x1 - x0) * n))
        return pts[int(t)] + (pts[int(t) + 1] - pts[int(t)]) * (t - int(t))

    marks = [(x0 + math.log(f / 20) / math.log(1000) * (x1 - x0)) * scale for _, f, _ in CASES[case]]
    seen = [abs(line(x) - curve(x + 0.5)) / scale for x in range(int((x0 + 3) * scale), int((x1 - 3) * scale))
            if abs(curve(x + 1.5) - curve(x - 0.5)) < 0.5 and all(abs(x - m) > 5 * scale for m in marks)]
    ok(len(seen) > 10 and sorted(seen)[len(seen) // 2] <= 0.5, "%s: the curve is drawn where the bands add up to (%.2f px off)" % (who, sorted(seen)[len(seen) // 2] if seen else -1))
    for b, (g, f, _) in enumerate(CASES[case]):
        ex = marks[b]
        dot = []
        for x in range(max(int(ex) - 6 * scale, int(x0 * scale)), min(int(ex) + 6 * scale, int(x1 * scale))):
            for y in range(top, bottom):
                if diff(at(x, y), COLOURS[b]) < 40:
                    dot.append((x + 0.5, y + 0.5))
        ok(len(dot) >= (2 if case == "ends" and b != 1 else 6 * scale * scale), "%s: band %d has its mark (%d)" % (who, b + 1, len(dot)))
        if not dot:
            continue
        cy = sum(p[1] for p in dot) / len(dot)
        ok(max(p[1] for p in dot) - min(p[1] for p in dot) + 1 <= 6 * scale, "%s: band %d is a small dot" % (who, b + 1))
        off = abs(cy - curve(ex)) / scale
        ok(off <= 0.5, "%s: band %d stands on the curve (%.2f px off)" % (who, b + 1, off))
    # the area: along one row between the curve and 0 dB no pixel differs from the next
    if case in ("smile", "frown", "most", "least"):
        for side in (-1, 1):
            y, tints = int(mid + side * 4 * scale), []
            for x in range(int((x0 + 2) * scale), int((x1 - 2) * scale)):
                c = line(x)
                if (c - y) * side > 3 * scale:
                    tints.append((x, at(x, y)))
            jumps = sum(1 for (xa, a), (xb, b) in zip(tints, tints[1:]) if xb == xa + 1 and diff(a, b) > 2)
            ok(jumps <= 12 * scale, "%s: the area %s 0 dB is even (%d jumps)" % (who, "below" if side > 0 else "above", jumps))  # (the grid's three lines)


jobs = [(c, "dark", s, w) for c in CASES for s in (1, 2) for w in (200, 340)] + \
       [(c, t, 2 if w == 200 else 1, w) for c in ("smile", "near") for t in ("light", "high-dark", "high-light") for w in (200, 340)]
with ThreadPoolExecutor(3) as pool:
    for job, done in zip(jobs, pool.map(shoot, jobs)):
        measure(job, done)
print("%d checks passed, %d failed" % (passed, failures))
sys.exit(1 if failures else 0)
