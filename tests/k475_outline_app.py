#!/usr/bin/env python3
# Gridline - K-475 A4: the focused pane gets exactly one outline. In the high-contrast themes the focus colour
# is used for nothing else, so the app's own frame (hidden, isolated config folder and HOME, SDL's dummy audio
# driver, 1440x900, Studio) is read for it: Ctrl+F6 three times (top bar, Browser, Channel rack), Tab on to a
# knob, then count the long horizontal and vertical runs of the focus colour. One outline: two horizontal
# bands (its top and bottom edges) and two vertical ones (its sides); ImGui's own navigation frame around the
# rack's inner rows region made four of each. The knob's ring is short and not counted. At 100% and 200%,
# high-dark and high-light. K-475 A9: with a11y.focusWidth 2 and 4, the ring leaves its label ("Swing", drawn text
# right of the knob, at 100%) at least 2 px of clean background on the ring's centre row. K-475 A4c: at 200% the same 2 px
# from the next knob's value arc.
#   python3 k475_outline_app.py <gridline-app> <song> <out dir>
import os
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
FOCUS = {"high-dark": (0x00, 0xE5, 0xFF), "high-light": (0x00, 0x50, 0xD0)}  # core/HighContrast.h focus


def ok(cond, msg):
    print(("ok - " if cond else "FAIL: ") + msg, flush=True)
    if not cond:
        failures.append(msg)


def read_ppm(path):
    with open(path, "rb") as f:
        data = f.read()
    parts = data.split(b"\n", 3)
    w, h = (int(x) for x in parts[1].split())
    return w, h, parts[3]


def bands(lengths, minrun):
    """Indices (rows or columns) with a run of at least `minrun` focus pixels, grouped into bands."""
    idx = [i for i, n in enumerate(lengths) if n >= minrun]
    out = []
    for i in idx:
        if out and i - out[-1][1] <= 1:
            out[-1][1] = i
        else:
            out.append([i, i])
    return out


def runs(w, h, px, col):
    rows, cols = [0] * h, [0] * w
    best_c, cur_c = [0] * w, [0] * w
    for y in range(h):
        best = cur = 0
        base = y * w * 3
        for x in range(w):
            hit = px[base + x * 3] == col[0] and px[base + x * 3 + 1] == col[1] and px[base + x * 3 + 2] == col[2]
            cur = cur + 1 if hit else 0
            best = max(best, cur)
            cur_c[x] = cur_c[x] + 1 if hit else 0
            best_c[x] = max(best_c[x], cur_c[x])
        rows[y] = best
    return rows, best_c


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)
ctrl = "super" if sys.platform == "darwin" else "ctrl"
script = ""
fr = 4
for _ in range(3):
    script += f"{fr} mod {ctrl} 1\n{fr + 1} key f6\n{fr + 2} mod {ctrl} 0\n"
    fr += 6
script += f"{fr + 4} a11y tabknob\n{fr + 8} a11y state\n"
frames = fr + 14
def next_knob(path, sx, item_x, item_y):
    """The left edge of the knob right of the one at (item_x, item_y), in the frame's pixels, by its own rectangle in the
    accessibility tree (a flat knob's own value ring lies between the focus and it), and the focused knob's rectangle."""
    rects = []
    with open(path, encoding="utf-8") as f:
        for line in f:
            c = line.rstrip("\n").split("\t")
            if len(c) >= 8 and c[1].startswith("channelRack/") and c[2] == "slider":
                rects.append([float(v) * sx for v in c[-1].split(",")])
    own = max((r for r in rects if (r[0] + r[2]) / 2 < item_x and r[1] <= item_y <= r[3]), default=None)
    if own is None:
        return None, None
    right = [r[0] for r in rects if r[0] >= own[2] and r[1] < own[3] and r[3] > own[1]]
    return (min(right) if right else None), own


def ring_gap(w, h, px, col, hb, vb):
    """The ring's pixels (focus colour off the pane outline's bands), then the background between its last ink pixel
    and the next ink on its centre row. Ink is any pixel more than 24 levels (in any channel) off the background read
    just above the ring: a row's panel shades the background a level or two, and a knob's soft shadow is not ink (an
    exact match counted them as ink). The ring's pixels are blends of the focus colour over that background, so other
    ink touching the ring leaves 0. (None, None) when no ring is found."""
    on_band = set()
    for b in hb:
        on_band.update(("r", y) for y in range(b[0] - 1, b[1] + 2))
    for b in vb:
        on_band.update(("c", x) for x in range(b[0] - 1, b[1] + 2))
    pts = []
    for y in range(h):
        if ("r", y) in on_band:
            continue
        base = y * w * 3
        for x in range(w):
            if ("c", x) in on_band:
                continue
            if px[base + x * 3] == col[0] and px[base + x * 3 + 1] == col[1] and px[base + x * 3 + 2] == col[2]:
                pts.append((x, y))
    if not pts:
        return None, None
    y0, y1 = min(p[1] for p in pts), max(p[1] for p in pts)
    yc = (y0 + y1) // 2
    xr = max(p[0] for p in pts if abs(p[1] - yc) <= 1)
    at = lambda x, y: tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3])
    bg = at(xr + 3, y0 - 3)  # the background, above the label's line
    ink = lambda c: max(abs(c[i] - bg[i]) for i in range(3)) > 24
    k = max(range(3), key=lambda i: abs(col[i] - bg[i]))

    def ring_px(c):  # a blend of the focus colour over the background: the ring's stroke or its anti-aliased edge
        a = (c[k] - bg[k]) / (col[k] - bg[k])
        return 0.0 <= a <= 1.0 and all(abs(c[i] - (bg[i] + a * (col[i] - bg[i]))) <= 8 for i in range(3))

    x = xr + 1
    while x < w and ink(at(x, yc)) and ring_px(at(x, yc)):
        x += 1
    clean = 0
    while x < w and not ink(at(x, yc)):
        clean += 1
        x += 1
    return clean, (xr, yc)


for theme, scale, width in [(t, sc, wd) for t in ("high-dark", "high-light") for sc in (1, 2) for wd in (2, 4)]:
    if True:
        tag = f"{theme}_{scale}x_{width}px"
        d = os.path.join(OUT, tag)
        cfg = os.path.join(d, "cfg")
        os.makedirs(os.path.join(cfg, "gridline"))
        with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
            f.write('{"format": "gridline-settings", "values": {"theme.mode": "%s", "a11y.focusWidth": %d}}\n' % (theme, width))
        shutil.copy(SONG, os.path.join(d, "song.gridline.json"))
        with open(os.path.join(d, "keys.txt"), "w") as f:
            f.write(script)
        env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
                   GRIDLINE_REDUCED_MOTION="1", GRIDLINE_CONFIG_HOME=cfg, HOME=cfg)
        shot = os.path.join(d, "frame.ppm")
        r = subprocess.run([APP, os.path.join(d, "song.gridline.json"), "--hidden", "--no-ui-sounds", "--fixed-dt", "16",
                            "--size", "1440x900", "--ui-scale", str(scale), "--layout", "studio", "--frames", str(frames),
                            "--dev-input", os.path.join(d, "keys.txt"), "--screenshot", shot, "--a11y-dump", os.path.join(d, "tree.tsv")],
                           env=env, capture_output=True, text=True, timeout=240)
        ok(r.returncode == 0 and os.path.exists(shot), f"{tag}: the app ran ({r.returncode})")
        if not os.path.exists(shot):
            continue
        ok("on=1 pane=Channel rack" in r.stdout, f"{tag}: control focus is on the Channel rack")
        w, h, px = read_ppm(shot)
        rows, cols = runs(w, h, px, FOCUS[theme])
        hb, vb = bands(rows, 150), bands(cols, 100)
        ok(len(hb) == 2, f"{tag}: one outline: two horizontal edges in the focus colour ({hb})")
        ok(len(vb) == 2, f"{tag}: one outline: two vertical edges in the focus colour ({vb})")
        ring = sum(1 for n in rows if 0 < n < 60)
        ok(ring > 0, f"{tag}: the focused knob shows its ring")
        clean, at = ring_gap(w, h, px, FOCUS[theme], hb, vb)
        # at 100% the first knob is the rack's Swing, its label right of it; at 200% a row's pan, the next knob's value
        # arc right of it (the arc reaches past its item: K-475 A4c keeps the ring clear of it as well)
        what = "its label" if scale == 1 else "the next knob's value arc"
        if scale == 2 and at is not None:  # to the next knob itself, not to the focused knob's own value ring
            app_w = max(float(l.rstrip("\n").split("\t")[-1].split(",")[2]) for l in open(os.path.join(d, "tree.tsv"), encoding="utf-8")
                        if not l.startswith("#") and l.split("\t")[2] == "app")
            left, own = next_knob(os.path.join(d, "tree.tsv"), w / app_w, *at)
            edge = max((x for y in range(int(own[1]), int(own[3]) + 1) for x in range(int(own[0]) - 8, int(left or own[2]) + 8)
                        if tuple(px[(y * w + x) * 3:(y * w + x) * 3 + 3]) == FOCUS[theme]), default=None) if own else None
            clean = int(left - (edge + 1)) if left is not None and edge is not None else None
        ok(clean is not None and clean >= 2 * scale, f"{tag}: the ring leaves {what} {clean} px of background (at least 2 design px = {2 * scale}; ring edge {at})")

if failures:
    print(f"FAILED: {len(failures)}")
    sys.exit(1)
print("all passed")
