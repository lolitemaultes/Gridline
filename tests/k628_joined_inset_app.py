#!/usr/bin/env python3
"""Gridline - K-628: the lit cell of a joined row has the same distance to the row's edge on all sides, also in a low row,
and both have the layout's own corners: square in the Tracker, round in Studio.

Measured on the Track Receipt's file filter (its first cell is lit) in the Tracker (18 px high) and in Studio, Dark and
Light, 100 % and 200 %. Fail-first: in the Tracker the lit cell covered the row's top and bottom edge and left 2 px at the
left, with round corners.
Usage: k628_joined_inset_app.py <gridline-app> <gridline_track_receipt_fixture> <out dir>"""
import json
import os
import shutil
import subprocess
import sys

app, fixture, out = (os.path.abspath(a) for a in sys.argv[1:4])
shutil.rmtree(out, ignore_errors=True)
bad = n = 0


def ok(cond, what):
    global bad, n
    n += 1
    bad += not cond
    print("%s %d - %s" % ("ok" if cond else "not ok", n, what))


def rows(path):
    return [x.split("\t") for x in open(path, encoding="utf-8").read().splitlines()[1:]]


def near(a, b, t=5):
    return max(abs(x - y) for x, y in zip(a, b)) <= t


for layout in ("tracker", "studio"):
    for theme in ("dark", "light"):
        for sc in (1, 2):
            tag = "%s_%s_%d" % (layout, theme, sc)
            d = os.path.join(out, tag)
            for sub in ("home", "gridline"):
                os.makedirs(os.path.join(d, sub))
            json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout, "theme.mode": theme, "ui.darkTheme": theme == "dark"}},
                      open(d + "/gridline/settings.json", "w", encoding="utf-8"))
            subprocess.run([fixture, d + "/proj", "heard"], check=True, stdout=subprocess.DEVNULL)
            env = dict(os.environ, CI="1", HOME=d + "/home", GRIDLINE_CONFIG_HOME=d, GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_NO_NETWORK="1",
                       GRIDLINE_TRACK_RECEIPT_DEMO="picker", SDL_AUDIODRIVER="dummy", GRIDLINE_CRASH_TEST_SENTINEL=d + "/sentinel")
            r = subprocess.run([app, d + "/proj/heard.json", "--hidden", "--no-update-check", "--no-ui-sounds", "--size", "%dx%d" % (1280 * sc, 900 * sc), "--ui-scale", str(sc),
                                "--frames", "40", "--align-audit", d + "/a.tsv", "--screenshot", d + "/x.ppm"], env=env, capture_output=True, timeout=240)
            ok(r.returncode == 0, tag + ": the app ran")
            if r.returncode:
                continue
            word = next(([float(v) for v in t[1:5]] for t in rows(d + "/a.tsv.texts.tsv") if t[0].startswith("Track Receipt") and t[8].startswith("All(")), None)
            boxes = [[float(v) for v in t[1:5]] for t in rows(d + "/a.tsv.tracks.tsv") if t[0].startswith("Track Receipt")]
            box = next((b for b in boxes if word and b[0] <= word[0] <= b[0] + b[2] and b[1] <= word[1] + word[3] / 2 <= b[1] + b[3]), None)
            ok(box is not None, tag + ": the filter row is found")
            if not box:
                continue
            head, size, _, px = open(d + "/x.ppm", "rb").read().split(b"\n", 3)
            w = int(size.split()[0])

            def at(x, y):
                i = (y * w + x) * 3
                return tuple(px[i:i + 3])

            x0, y0, x1, y1 = (round(v * sc) for v in (box[0], box[1], box[0] + box[2], box[1] + box[3]))
            cx, cy = round((word[0] - 4) * sc), (y0 + y1) // 2  # beside the word, inside the lit cell

            def lit(x, y):  # the lit cell's face: not as the same place of the last cell, which is not lit
                return not near(at(x, y), at(x0 + x1 - 1 - x, y), 6)
            left = next((k for k in range(cx - x0) if lit(x0 + k, cy)), -1)
            top = next((k for k in range(cy - y0) if lit(cx, y0 + k)), -1)
            foot = next((k for k in range(y1 - cy) if lit(cx, y1 - 1 - k)), -1)
            ok(left == top == foot and left >= sc, "%s: a row %d px high, the lit cell stands %d px in at the left, %d at the top, %d at the bottom" % (tag, y1 - y0, left, top, foot))
            # (square: the corner has the edge's own colour; a round one is mixed with the row behind it)
            corner = near(at(x0 + left, y0 + top), at(x0 + left + 5 * sc, y0 + top), 2), near(at(x0 + left, y1 - 1 - foot), at(x0 + left + 5 * sc, y1 - 1 - foot), 2)
            ok(corner == ((True, True) if layout == "tracker" else (False, False)), "%s: the lit cell's corners are %s (%s)" % (tag, "square" if layout == "tracker" else "round", corner))
            ends = [near(at(x0, y0), at(x0, y0 + 8 * sc), 12), near(at(x1 - 1, y1 - 1), at(x1 - 1, y1 - 1 - 8 * sc), 12)]
            ok(all(ends) if layout == "tracker" else not any(ends), "%s: the row's own corners too (%s)" % (tag, ends))
print("1..%d" % n)
sys.exit(1 if bad else 0)
