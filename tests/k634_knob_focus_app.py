#!/usr/bin/env python3
# Gridline - K-634: keyboard focus on a small flat knob (the Channel rack's pan and volume, 22 px, 2 px apart). A ring
# round it has no room there and one on its face would hide the value, so its whole cap takes the focus colour. The app's
# own frame with the focus is compared with the one without, in all four themes, at 100% and 200%, with the outline 2 and
# 4 px wide (Settings > Accessibility):
#   1. the cap is at least 3:1 off the cap without focus
#   2. the value ring keeps every pixel
#   3. no pixel of a neighbouring control changes, and none between the knob and the next one
#   (with 4 px as with 2 px: the outline's width changes nothing on it)
# And a 30 px knob in an editor window shown at 75 % (a Layer's macros, 22.5 px on screen): what counts is the size it is
# shown at, so it gets the lit cap too; at 100 % the same knob has room for the ring on its face and its cap stays.
#   python3 k634_knob_focus_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []


def ok(cond, msg):
    print(("ok - " if cond else "not ok - ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def read_ppm(path):
    with open(path, "rb") as f:
        parts = f.read().split(b"\n", 3)
    w, h = (int(v) for v in parts[1].split())
    return w, h, parts[3]


def run(tag, theme, scale, width, at=None, before="", extra=(), **settings):
    d = os.path.join(OUT, tag)
    shutil.rmtree(d, ignore_errors=True)
    os.makedirs(os.path.join(d, "cfg", "gridline"))
    with open(os.path.join(d, "cfg", "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"theme.mode": theme, "a11y.focusWidth": width, "ui.layoutChosen": True,
                                                             "ui.stage.welcomed": True, **settings}}, f)
    shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
    ctrl = "super" if sys.platform == "darwin" else "ctrl"
    script = before or "".join("%d mod %s 1\n%d key f6\n%d mod %s 0\n" % (f, ctrl, f + 1, f + 2, ctrl) for f in (4, 10, 16))
    if at:
        script += "24 move %.1f %.1f\n26 a11y focushover\n28 a11y state\n" % at
    script += "30 move 5 895\n40 toasts clear\n"  # (the pointer away: no hover look, no tooltip)
    with open(os.path.join(d, "keys.txt"), "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_REDUCED_MOTION="1",
               GRIDLINE_CONFIG_HOME=os.path.join(d, "cfg"), HOME=os.path.join(d, "cfg"))
    shot, tree = os.path.join(d, "frame.ppm"), os.path.join(d, "tree.tsv")
    r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", "1440x900",
                        "--ui-scale", str(scale), "--layout", "studio", "--frames", "60", "--dev-input", os.path.join(d, "keys.txt"),
                        "--a11y-dump", tree, "--screenshot", shot, *extra], env=env, capture_output=True, text=True, timeout=240)
    with open(os.path.join(d, "out.txt"), "w", encoding="utf-8") as f:
        f.write(r.stdout)
    if r.returncode != 0 or not os.path.exists(shot) or not os.path.exists(tree):
        ok(False, "%s: the app wrote its frame and tree (%d)" % (tag, r.returncode))
        return None, {}
    img, nodes, k = read_ppm(shot), {}, 1.0
    with open(tree, encoding="utf-8") as f:
        for line in f:
            c = line.rstrip("\n").split("\t")
            if line.startswith("#") or len(c) < 8:
                continue
            rect = [float(v) for v in c[-1].split(",")]
            if c[2] == "app":
                k = img[0] / (rect[2] - rect[0])
            nodes[c[1]] = rect
    return img, {i: [v * k for v in r] + [k] for i, r in nodes.items()}


def at(img, x, y):
    i = (int(y) * img[0] + int(x)) * 3
    return tuple(img[2][i:i + 3])


def contrast(a, b):
    def lum(c):
        v = [x / 255 for x in c]
        v = [x / 12.92 if x <= 0.04045 else ((x + 0.055) / 1.055) ** 2.4 for x in v]
        return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2]
    x, y = sorted((lum(a), lum(b)))
    return (y + 0.05) / (x + 0.05)


for theme in ("dark", "light", "high-dark", "high-light"):
    for scale in (1, 2):
        base, nodes = run("%s_%dx" % (theme, scale), theme, scale, 2)
        rows = sorted((r[1], i[:-4]) for i, r in nodes.items() if i.startswith("channelRack/row") and i.endswith("/pan"))
        if base is None or len(rows) < 3:
            ok(False, "%s %dx: the Channel rack shows its rows (%d)" % (theme, scale, len(rows)))
            continue
        # the selected row first, then one with a row above and below
        for row, knob, width in ((rows[0][1], "pan", 2), (rows[1][1], "pan", 2), (rows[1][1], "volume", 2), (rows[1][1], "pan", 4)):
            who = "%s %d%% %s %s, %d px" % (theme, scale * 100, "row %d" % (1 + [r[1] for r in rows].index(row)), knob, width)
            x0, y0, x1, y1, k = nodes[row + "/" + knob]
            r, cx, cy = (x1 - x0) / 2, (x0 + x1) / 2, (y0 + y1) / 2
            img, _ = run("%s_%dx_%s_%s_%d" % (theme, scale, "sel" if row == rows[0][1] else "row", knob, width), theme, scale, width, (cx / k, cy / k))
            if img is None:
                continue
            cap = at(base, cx, cy + r * 0.48)
            lit = at(img, cx, cy + r * 0.48)
            ok(contrast(cap, lit) >= 3.0, "%s: the focus shows on the cap, %.2f:1" % (who, contrast(cap, lit)))
            ring, out, near = 0, 0, 0
            others = [n for i, n in nodes.items() if i.startswith(("channelRack/row",)) and i != row + "/" + knob and i.count("/") == 2 and n[2] > n[0]
                      and not (n[0] <= x0 and n[2] >= x1)]
            for y in range(int(y0 - 10 * k), int(y1 + 10 * k)):
                for x in range(int(x0 - 10 * k), int(x1 + 10 * k)):
                    if at(base, x, y) == at(img, x, y):
                        continue
                    d = ((x + 0.5 - cx) ** 2 + (y + 0.5 - cy) ** 2) ** 0.5
                    if d > r:
                        out += 1
                    elif d > r * 0.72:  # (a 22 px knob: the cap ends at 7 px, its soft edge at 7.7, the ring starts at 8.5)
                        ring += 1
                    near += any(n[0] <= x < n[2] and n[1] <= y < n[3] for n in others)
            ok(ring == 0, "%s: the value ring keeps every pixel (%d changed)" % (who, ring))
            ok(near == 0 and out == 0, "%s: nothing beside the knob changes (%d on neighbours, %d in all)" % (who, near, out))

# A Layer's window at 75 % and at 100 %: its second macro, found by the window's own report.
LAYER = "1 flatknobs 1\n2 layered load 1\n22 edzoom channelsettings\n22 layered\n22 a11y top\n"
for theme in ("dark", "light"):
    for scale, zooms in ((1, (0.75, 1.0)), (2, (0.75,))):  # (at 200 % the full size does not fit the screen)
        for zoom in zooms:
            who = "%s_%dx_editor%d" % (theme, scale, zoom * 100)
            kw = {"before": LAYER, "extra": ("--hide", "rack"), "ui.editorZoom": "(layer)=%g" % zoom}
            base, nodes = run(who, theme, scale, 2, **kw)
            with open(os.path.join(OUT, who, "out.txt"), encoding="utf-8") as f:
                said = f.read()
            z = re.search(r"edzoom channelsettings: type \(layer\) zoom ([\d.]+) .*?origin ([-\d.]+),([-\d.]+)", said)
            m = re.search(r"^  macro 1 ([-\d.]+) ([-\d.]+)", said, re.M)
            if base is None or not z or not m or abs(float(z[1]) - zoom) > 0.001:
                ok(False, "%s: the Layer's window is shown at %d%%" % (who, zoom * 100))
                continue
            ox, oy = float(z[2]), float(z[3])
            x, y = ox + (float(m[1]) - ox) * zoom, oy + (float(m[2]) - oy) * zoom
            img, _ = run(who + "_focus", theme, scale, 2, (x, y), **kw)
            if img is None:
                continue
            k = next(iter(nodes.values()))[-1]
            cx, cy, r = x * k, y * k, 15 * zoom * k
            # both sides of the cap's middle, clear of the pointer (it points down left at 0)
            c = [contrast(at(base, cx + dx * r, cy + dy * r), at(img, cx + dx * r, cy + dy * r)) for dx, dy in ((0.35, 0), (0, -0.35))]
            if zoom < 1:
                ok(min(c) >= 3.0, "%s: a 30 px knob shown at 22.5 px lights its cap, %.2f:1" % (who, min(c)))
            else:
                changed = any(at(base, px, py) != at(img, px, py) for py in range(int(cy - r - 6 * k), int(cy + r + 6 * k))
                              for px in range(int(cx - r - 6 * k), int(cx + r + 6 * k)))
                ok(max(c) < 1.05 and changed, "%s: at its full 30 px the cap stays and the focus shows as a ring, %.2f:1" % (who, max(c)))

if failures:
    print("FAILED: %d" % len(failures))
    sys.exit(1)
print("all passed")
