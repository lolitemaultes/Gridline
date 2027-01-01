#!/usr/bin/env python3
# Gridline - K-538 (taken off the K-542 sweep): every Settings section box is closed at the bottom. The default
# control style (Slate) drew a section as a recessed well: its inner shadow shows on the top and the sides only, and
# a light lip sat on the box's last row, so in Dark the last row read as the page and in Light the side lines just
# stopped: the box looked cut off. The app's own frame (hidden, isolated config and HOME, SDL's dummy audio) of the
# General page is read at each box's own frame (GRIDLINE_SECTION_GEO, K-544's, prints them): the box's last row
# must be one line across it (clearly darker than its face a few rows up, the row above it the face again: no second
# line), not the face or the page; in Dark the light lip shows just below the box (it sat on the box's last row, where
# K-544's line now is), and the bottom line meets both side lines (no face at the corners). Dark and Light, at 100%
# and 200%.
#   python3 k538_settings_section_edge_app.py <gridline-app> <out dir>
import os
import shutil
import subprocess
import sys

APP, OUT = sys.argv[1:3]
failures = []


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


def lum(px, w, x, y):
    i = (y * w + x) * 3
    return (px[i] * 299 + px[i + 1] * 587 + px[i + 2] * 114) // 1000


def check(theme, scale):
    out = os.path.join(OUT, f"{theme}_{scale}")
    shutil.rmtree(out, ignore_errors=True)
    cfg = os.path.join(out, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(out, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        f.write('{"format": "gridline-settings", "values": {"theme.mode": "%s", "ui.layoutChosen": true}}\n' % theme)
    env = dict(os.environ, GRIDLINE_SECTION_GEO="1", SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all",
               GRIDLINE_QUIET_WINDOWS="1", HOME=os.path.join(out, "home"), GRIDLINE_CONFIG_HOME=cfg,
               GRIDLINE_CACHE_DIR=os.path.join(out, "cache"))
    size = "1440x900" if scale == 1 else "2560x1700"
    shot = os.path.join(out, "general.ppm")
    cmd = [APP, "--hidden", "--no-ui-sounds", "--fixed-dt", "16", "--size", size, "--ui-scale", str(scale),
           "--show", "settings:5", "--frames", "30", "--screenshot", shot]
    r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=300)
    if r.returncode != 0 or not os.path.exists(shot):
        ok(False, f"{theme} {scale}x: the app ran and wrote its frame (rc {r.returncode})")
        return
    w, h, px = read_ppm(shot)
    # GRIDLINE_SECTION_GEO (K-544): every boxed section's frame, "sectiongeo x0 y0 x1 y1 clip <y> <caption>", each
    # frame; the last report of each caption is read, in drawing order.
    seen = {}
    for line in r.stderr.splitlines():
        p = line.split(" ", 7)
        if len(p) >= 7 and p[0] == "sectiongeo":
            seen[p[7] if len(p) > 7 else ""] = tuple(int(float(v)) for v in p[1:5])
    boxes = [v + (k,) for k, v in seen.items()]
    boxes.sort(key=lambda b: b[1])
    boxes = [b for b in boxes if b[3] * scale < h and b[2] - b[0] > 200]
    if not boxes:
        ok(False, f"{theme} {scale}x: the General page's section boxes are reported")
        return
    for (bx0, by0, bx1, by1, cap) in boxes[:2]:  # (the first two are whole in view at both sizes)
        # the frame is in interface points: the picture is `scale` pixels to the point
        x0, y0, x1, y1 = bx0 * scale, by0 * scale, bx1 * scale, by1 * scale
        xs = range(x0 + 24 * scale, x1 - 24 * scale)

        def row(y):
            v = sorted(lum(px, w, x, y) for x in xs)
            return v[len(v) // 2]  # (the median: a stray control or text pixel does not move it)
        face = row(y1 - 4 * scale)  # the box's bottom padding: face only
        edge = min(row(y1 - k) for k in range(1, scale + 1))  # its last row (rows, at 200%)
        above = row(y1 - scale - 1)  # the row above the edge line: face again (one line, not two)
        ok(edge + 5 <= face, f"{theme} {scale}x: '{cap}' (points {bx0},{by0}..{bx1},{by1}) is closed at the bottom: its last "
                             f"row is a line darker than its face ({edge} vs {face})")
        ok(abs(above - face) <= 4, f"{theme} {scale}x: '{cap}' has one bottom line, not two: the row above it is the face "
                                   f"({above} vs {face})")
        # the corners join: on the bottom row, from each side line some 12 px in, no pixel is the face (the line ran
        # between the rounded corners and stopped short of the side lines)
        last = y1 - 1
        left = max(lum(px, w, x, last) for x in range(x0, x0 + 12 * scale))
        right = max(lum(px, w, x, last) for x in range(x1 - 12 * scale, x1))
        ok(left + 5 <= face and right + 5 <= face,
           f"{theme} {scale}x: '{cap}': its bottom line meets both side lines (lightest bottom-row pixel at the corners "
           f"{left} / {right} vs face {face})")
        # GSF: the line ends with the box: at both corners (left of the lip) the row below it and, right of the box, its
        # last row are the page (the line lay across two rows and stood half a pixel out at the right at 200 %)
        gap = lum(px, w, x0 + scale, y1 + 6 * scale)
        side = lum(px, w, x0, y1 - 20 * scale)
        ok(abs(row(y1 - 1) - side) <= 4, f"{theme} {scale}x: '{cap}': its bottom line is as dark as its sides ({row(y1 - 1)} vs {side})")
        below = [lum(px, w, x, y1) for x in (x0, x0 + 1, x1 - 2, x1 - 1)]
        beside = lum(px, w, x1, y1 - 1)
        ok(max(abs(v - gap) for v in below) <= 3 and abs(beside - gap) <= 3,
           f"{theme} {scale}x: '{cap}': its bottom line ends with the box (below the corners {below}, beside {beside}, page {gap})")
        if theme == "dark":  # the lip catches the light below the box, not on its last row (Light's lip is white on white)
            page = row(y1 + 6 * scale)  # the gap between two boxes: the page
            lip = max(row(y1 + k) for k in range(0, 2 * scale + 1))
            ok(lip >= page + 4, f"dark {scale}x: '{cap}': the light lip shows just below the box ({lip} vs the page {page})")


for theme in ("dark", "light"):
    for scale in (1, 2):
        check(theme, scale)

print(f"({len(failures)} failed)")
sys.exit(1 if failures else 0)
