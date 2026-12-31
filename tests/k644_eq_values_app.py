#!/usr/bin/env python3
# Gridline - K-644: the gain and frequency beside the Mixer's equalizer are whole in the narrowest inspector (200 px: they
# were cut off, "+9.0  1..."). Two songs that differ in the last shown figure of a frequency must look different there, and
# the longest value keeps clear of the FREQ label. The frequencies end on one line, whatever the gains' lengths (the widest
# inspector too). The app's own frames, Dark and Light, at 100% and 200%.
#   python3 -I k644_eq_values_app.py <gridline-app> <song> <out dir>
import json
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = 0


def ok(cond, msg):
    global failures
    print(("ok - " if cond else "not ok - ") + msg, flush=True)
    failures += not cond


def run(tag, bands, light, scale, inspector=200):
    """The picture of the values (and FREQ) as rows of pixels."""
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "gridline"))
    with open(SONG, encoding="utf-8") as f:
        song = json.load(f)
    while len(song["mixer"]) < 40:  # (with room to spare beside the strips the inspector is wider)
        track = {k: v for k, v in song["mixer"][1].items() if k in ("name", "color")}
        song["mixer"].append(dict(track, id=song["nextId"]))
        song["nextId"] += 1
    song["mixer"][1]["eq"] = [{"gain": g, "freq": f, "q": 0.7} for g, f in bands]
    with open(os.path.join(d, "song.gridline.json"), "w", encoding="utf-8") as f:
        json.dump(song, f)
    fold = {"ui.mixer.fold." + s: 1 for s in ("effects", "sends", "strip")}
    with open(os.path.join(d, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.stage.welcomed": True, "ui.mixerInspectorW.compact": inspector,
                                                             "ui.mixer.fold.eq": 0, **fold}}, f)
    with open(os.path.join(d, "in.txt"), "w") as f:
        f.write("20 toasts clear\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_CONFIG_HOME=d, HOME=d)
    shot, tree = os.path.join(d, "frame.ppm"), os.path.join(d, "tree.tsv")
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900", "--scale", str(scale),
                        "--show", "mixer", "--mixer-view", "compact,sel1-1", "--frames", "30", "--dev-input", os.path.join(d, "in.txt"), "--a11y-dump", tree,
                        "--screenshot", shot] + (["--light"] if light else []), env=env, capture_output=True, text=True, timeout=240)
    rects, k = {}, 1.0
    if r.returncode == 0 and os.path.exists(tree) and os.path.exists(shot):
        with open(shot, "rb") as f:
            _, size, _, px = f.read().split(b"\n", 3)
        w = int(size.split()[0])
        with open(tree, encoding="utf-8") as f:
            for line in f:
                c = line.rstrip("\n").split("\t")
                if line.startswith("#") or len(c) < 8:
                    continue
                rects[c[1]] = [float(v) for v in c[-1].split(",")]
                if c[2] == "app":
                    k = w / (rects[c[1]][2] - rects[c[1]][0])
        os.remove(shot)
    head, f, q = (rects.get("mixer/inspector/eq/" + n) for n in ("header", "band[#band:1]/f", "band[#band:1]/q"))
    if not (head and f and q):
        ok(False, "%s: the equalizer is shown (%d)" % (tag, r.returncode))
        return None
    if tag.endswith("a"):
        ok(head[2] - head[0] < 190, "%s: the inspector is at its narrowest (its sections are %.0f px wide)" % (tag, head[2] - head[0]))
    x0, x1, y0, y1, ym = (int(v * k) for v in (head[0], f[0] - 2, f[1], q[3], f[3]))
    rows = [[px[(y * w + x) * 3:(y * w + x) * 3 + 3] for x in range(x0, x1)] for y in range(y0, y1)]
    return rows, ym - y0, k


def one_edge(who, shot):
    rows, _, k = shot
    bg, n = rows[0][-1], len(rows[0])
    ink = lambda rs, x: any(sum(abs(p - q) for p, q in zip(row[x], bg)) > 90 for row in rs)
    ends = []
    for b in range(3):  # a value row's last ink left of its FREQ or BW: the first gap of 4 px from the right
        rs = rows[int((b * 14 + 1) * k):int((b * 14 + 12) * k)]
        label, x, gap = [ink(rows, i) for i in range(n)], n - 1, 0
        while x > 0 and not label[x]:
            x -= 1
        while x > 0 and gap < 4 * k:
            gap = 0 if label[x] else gap + 1
            x -= 1
        while x > 0 and not ink(rs, x):
            x -= 1
        ends.append(x / k)
    ok(max(ends) - min(ends) <= 1.5, "%s: the three frequencies end on one line (%s)" % (who, ", ".join("%.1f" % e for e in ends)))


for light in (False, True):
    for width in (200, 340):
        for name, bands in (("mixed", ((-18.0, 150), (6.0, 1000), (-12.0, 12000))), ("short", ((9.0, 40), (-6.0, 1000), (8.0, 5000)))):
            who = "%s, %d px, %s" % ("light" if light else "dark", width, name)
            shot = run("edge_%d_%d_%s" % (light, width, name), bands, light, 2, width)
            if shot:
                one_edge(who, shot)

for light in (False, True):
    for scale in (1, 2):
        who = "%s_%dx" % ("light" if light else "dark", scale)
        a = run(who + "_a", ((-18.0, 150), (6.0, 1000), (-12.0, 12000)), light, scale)
        if not a:
            continue
        for name, b in (("150 and 159 Hz", ((-18.0, 159), (6.0, 1000), (-12.0, 12000))), ("12.0k and 12.4k", ((-18.0, 150), (6.0, 1000), (-12.0, 12400)))):
            other = run(who + "_" + name[:2] + "b", b, light, scale)
            ok(other and other[0] != a[0], "%s: %s look different" % (who, name))
        rows, h, k = a
        bg = rows[0][-1]
        ink = [any(sum(abs(p - q) for p, q in zip(row[x], bg)) > 60 for row in rows[:h]) for x in range(len(rows[0]))]
        x = len(ink) - 1
        while x > 0 and not ink[x]:
            x -= 1
        end, gap = x, 0
        while x > 0 and gap < 4 * k:
            gap = 0 if ink[x] else gap + 1
            x -= 1
        width = (end - x - gap) / k
        ok(15 <= width <= 32, "%s: at least 4 px between the values and FREQ (%.0f px wide)" % (who, width))

if failures:
    print("FAILED: %d" % failures)
    sys.exit(1)
print("all passed")
