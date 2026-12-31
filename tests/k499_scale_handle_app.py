#!/usr/bin/env python3
# Gridline - K-499 (GitHub #93): the piano roll's time-scale handle, in the real app (hidden, isolated config
# folder and HOME, SDL's dummy audio driver), in Studio and Tracker:
#   - with two or more notes selected a handle sits just past the selection's right end (none with one note);
#   - dragging it right by half the span (less where the view is zoomed in) stretches starts and lengths x1.50
#     around the first start, the readout says "x1.50" while dragging, and the drag is one undo step that undo takes back;
#   - with Alt the selection stretches around its last end (x0.50 dragging left: the end stays put);
#   - with Shift the end follows the pointer off the grid (a factor no grid step gives).
#   python3 k499_scale_handle_app.py <gridline-app> <song.gridline.json> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, DEMO, OUT = sys.argv[1], sys.argv[2], sys.argv[3]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok " + msg)
    else:
        failures.append(msg)
        print("FAIL: " + msg)


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)


def run(tag, layout, script, frames, theme="dark", scale=1):
    cfg = os.path.join(OUT, "cfg_" + tag)
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    extra = []
    values = {"theme.mode": theme, "ui.darkTheme": theme == "dark"}
    if layout != "studio":
        values.update({"ui.layoutChosen": True, "ui.layoutDev": True, "ui.layout": layout, "keys.profile": layout, "ui.menuStyle": layout})
        extra = ["--layout-dev", "--layout", layout]
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": values}, f)
    song = os.path.join(cfg, "song.gridline.json")
    shutil.copyfile(DEMO, song)
    sp = os.path.join(OUT, tag + ".txt")
    with open(sp, "w") as f:
        f.write(script)
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_CONFIG_HOME=cfg, HOME=os.path.join(cfg, "home"))
    r = subprocess.run([APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size", "1440x900" if scale == 1 else "2880x1800",
                       "--ui-scale", str(scale)] + extra +
                       ["--edit", "0", "6", "--hide", "rack", "--dev-input", sp, "--frames", str(frames)], env=env, capture_output=True, text=True,
                       timeout=300)
    with open(os.path.join(OUT, tag + ".log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: the app ran (%d)" % (tag, r.returncode))
    return r.stdout


def handle(out, frame):
    m = re.search(r"scalehandle frame %d: shown (\d) hover (\d) dragging (\d) box ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) span (\d+) (\d+) count (\d+) "
                  r"readout x([0-9.]+) undo (\d+) tag ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) ([-0-9.]+) fill ([0-9A-F]+) popup ([0-9A-F]+) round ([0-9.]+) ink ([0-9A-F]+) valueink ([0-9A-F]+) "
                  r"inkbg ([0-9A-F]+) marker ([-0-9.]+) rows ([-0-9.]+) ([-0-9.]+) keys ([-0-9.]+) drawn ([-0-9.]+) ([-0-9.]+)" % frame, out)
    if not m:
        return None
    g = m.groups()
    return {"shown": g[0] == "1", "dragging": g[2] == "1", "box": tuple(float(v) for v in g[3:7]), "span": (int(g[7]), int(g[8])),
            "count": int(g[9]), "readout": g[10], "undo": int(g[11]), "tag": tuple(float(v) for v in g[12:16]), "fill": g[16], "popup": g[17],
            "round": float(g[18]), "ink": g[19], "valueink": g[20], "inkbg": g[21], "marker": float(g[22]),
            "rows": (float(g[23]), float(g[24])), "keys": float(g[25]), "drawn": (float(g[26]), float(g[27]))}


def contrast(a, b):  # WCAG contrast of two 0xAABBGGRR colours (opaque)
    def lum(h):
        v = int(h, 16)
        ch = [((v >> sh) & 255) / 255.0 for sh in (0, 8, 16)]
        ch = [c / 12.92 if c <= 0.03928 else ((c + 0.055) / 1.055) ** 2.4 for c in ch]
        return 0.2126 * ch[0] + 0.7152 * ch[1] + 0.0722 * ch[2]
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def notes(out, frame):
    m = re.search(r"notes frame %d: (\d+) notes[^\n]*\n((?:  note [^\n]*\n)*)" % frame, out)
    if not m:
        return None
    return [(int(a), int(b)) for a, b in re.findall(r"  note \d+ start (\d+) len (\d+)", m.group(2))]


# Four notes a beat apart (one beat = 96 ticks), all selected: span 0..384.
MAKE = "2 mknotes 4 96 96\n3 typing off\n8 pianosnap Step\n"  # snap on steps (24 ticks) in every layout
for layout in ("studio", "tracker"):
    make = MAKE
    if layout == "tracker":
        make += "4 tracker page Roll\n"
    # ---- the handle: none with one note selected, shown with four ----
    out = run(layout + "_geo", layout, make + "10 selnotes 0\n14 scalehandle\n16 selnotes 0,1,2,3\n20 scalehandle\n21 lane\n24 quit discard\n", 30)
    one, four = handle(out, 14), handle(out, 20)
    lane = re.search(r"lane frame 21: x0 ([-0-9.]+) pxPerTick ([0-9.]+)", out)
    ok(one is not None and not one["shown"], "%s: one note selected: no handle" % layout)
    ok(four is not None and four["shown"] and four["count"] == 4 and four["span"] == (0, 384), "%s: four notes selected: the handle, span 0..384" % layout)
    if not (four and four["shown"] and lane):
        continue
    x0, ppt = float(lane.group(1)), float(lane.group(2))
    bx0, by0, bx1, by1 = four["box"]
    ok(bx0 >= x0 + 384 * ppt - 0.5 and bx0 <= x0 + 384 * ppt + 12, "%s: it sits just past the selection's end (%.1f, end %.1f)" % (layout, bx0, x0 + 384 * ppt))
    cx, cy = int((bx0 + bx1) / 2), int((by0 + by1) / 2)
    # ---- drag right by half the span (192 ticks): x1.50 around the first start. Where the view is zoomed in so
    # far that the pointer would leave the grid (and the view would scroll along), a quarter (x1.25) or an
    # eighth (48 ticks: x1.12) of it. ----
    gx1 = float(re.search(r"lane frame 21: [^\n]* grid [-0-9.]+ [-0-9.]+ ([-0-9.]+)", out).group(1))
    dt = next((t for t in (192, 96, 48) if cx + t * ppt < gx1 - 40), 48)
    f = (384 + dt) / 384.0
    want = [(int(round(i * 96 * f)), int(round(96 * f))) for i in range(4)]
    dx = int(round(dt * ppt))
    for theme in ("dark", "light"):
        script = (make + "10 selnotes 0,1,2,3\n14 scalehandle\n16 move %d %d\n18 down 0\n20 move %d %d\n22 move %d %d\n24 scalehandle\n25 shot \"%s\"\n"
                  "26 up 0\n28 notes\n29 scalehandle\n32 undo\n34 notes\n36 quit discard\n") % (cx, cy, cx + 4, cy, cx + dx, cy,
                                                                                              os.path.join(OUT, "%s_%s_drag.ppm" % (layout, theme)))
        out = run("%s_%s_drag" % (layout, theme), layout, script, 40, theme)
        h0, hd, h1 = handle(out, 14), handle(out, 24), handle(out, 29)
        ok(hd is not None and hd["dragging"] and hd["readout"] == "%.2f" % f, "%s: the readout says x%.2f while dragging (%s)" % (layout, f, hd and hd["readout"]))
        if hd is not None:  # the readout tag: the pop-up colour, beside the handle (clear of it), centred on it, at least as tall
            (bx0, by0, bx1, by1), (tx0, ty0, tx1, ty1) = hd["box"], hd["tag"]
            if layout == "tracker":  # the Tracker's own classic look (K-524 rule): a square bevel box, the factor in the value ink
                ok(hd["round"] == 0.0, "%s: the readout is a square bevel box (rounding %.1f)" % (layout, hd["round"]))
                ok(hd["fill"] != hd["popup"], "%s: the readout is not the modern pop-up tag (%s)" % (layout, hd["fill"]))
                ok(hd["ink"] == hd["valueink"], "%s: the factor is in the Tracker's value ink (%s, value ink %s)" % (layout, hd["ink"], hd["valueink"]))
            else:
                ok(hd["fill"] == hd["popup"], "%s: the readout tag is the pop-up colour (%s, pop-up %s)" % (layout, hd["fill"], hd["popup"]))
            ok(tx0 >= bx1 + 4 or tx1 <= bx0 - 4, "%s: the readout tag sits clear of the handle (tag %.1f..%.1f, handle %.1f..%.1f)" % (layout, tx0, tx1, bx0, bx1))
            dy0, dy1 = hd["drawn"]  # as drawn, its shadow included: what the eye centres
            ok(abs((dy0 + dy1) - (by0 + by1)) * 0.5 <= 0.5 and ty1 - ty0 >= by1 - by0,
               "%s %s: the readout (as drawn, shadow included) is centred on the handle within 0.5 px and at least as tall (drawn %.1f..%.1f, handle %.1f..%.1f)"
               % (layout, theme, dy0, dy1, by0, by1))
            cr = contrast(hd["ink"], hd["inkbg"])
            ok(cr >= 4.5, "%s %s: the factor reads at 4.5:1 or more on its field (%.2f:1, ink %s on %s)" % (layout, theme, cr, hd["ink"], hd["inkbg"]))
            end0 = x0 + 384 * ppt  # the selection's end before the drag
            ok(abs(hd["marker"] - end0) <= 1.0 and hd["rows"][0] < cy < hd["rows"][1],
               "%s %s: while dragging, a marker at the selection's end before the drag (%.1f, end %.1f), over its rows (%.1f..%.1f)"
               % (layout, theme, hd["marker"], end0, hd["rows"][0], hd["rows"][1]))
        ok(h0 is not None and h1 is not None and h0["marker"] < 0 and h1["marker"] < 0,
           "%s %s: no marker before or after the drag (%s, %s)" % (layout, theme, h0 and h0["marker"], h1 and h1["marker"]))
        ns = notes(out, 28)
        ok(ns == want, "%s: x%.2f around the first start: %s" % (layout, f, ns))
        ok(h0 is not None and h1 is not None and h1["undo"] == h0["undo"] + 1, "%s: one undo step (%s -> %s)" % (layout, h0 and h0["undo"], h1 and h1["undo"]))
        ok(notes(out, 34) == [(0, 96), (96, 96), (192, 96), (288, 96)], "%s: undo takes it back" % layout)
    # ---- at 200 %: the readout and the handle on one centre (the same logical pointer path) ----
    script = (make + "10 selnotes 0,1,2,3\n16 move %d %d\n18 down 0\n20 move %d %d\n22 move %d %d\n24 scalehandle\n26 up 0\n30 quit discard\n"
              % (cx, cy, cx + 4, cy, cx + dx, cy))
    hb = handle(run(layout + "_200", layout, script, 34, "dark", 2), 24)
    ok(hb is not None and hb["dragging"] and abs((hb["drawn"][0] + hb["drawn"][1]) - (hb["box"][1] + hb["box"][3])) * 0.5 <= 0.5,
       "%s 200 %%: the readout (as drawn) is centred on the handle within 0.5 px (drawn %s, handle %s)" % (layout, hb and hb["drawn"], hb and hb["box"]))
    if layout != "studio":
        continue
    # ---- Studio: Alt, around the last end (x0.50 dragging left by 192 ticks) ----
    script = (make + "10 selnotes 0,1,2,3\n16 move %d %d\n18 down 0\n19 mod alt 1\n20 move %d %d\n22 move %d %d\n24 scalehandle\n26 up 0\n27 mod alt 0\n"
              "28 notes\n30 quit discard\n") % (cx, cy, cx - 4, cy, cx - dx, cy)
    out = run(layout + "_alt", layout, script, 34)
    ok(notes(out, 28) == [(192, 48), (240, 48), (288, 48), (336, 48)], "%s: Alt: x0.50 around the last end (it stays at 384): %s" % (layout, notes(out, 28)))
    # ---- Studio: Shift, off the grid (+50 ticks: x1.13, which no grid step gives) ----
    d50 = int(round(50 * ppt))
    script = (make + "10 selnotes 0,1,2,3\n16 move %d %d\n18 down 0\n19 mod shift 1\n20 move %d %d\n22 move %d %d\n24 scalehandle\n26 up 0\n"
              "27 mod shift 0\n28 notes\n30 quit discard\n") % (cx, cy, cx + 4, cy, cx + d50, cy)
    out = run(layout + "_shift", layout, script, 34)
    hs = handle(out, 24)
    ns = notes(out, 28)
    ok(hs is not None and ns is not None and len(ns) == 4 and ns[3][0] % 24 != 0 and 1.0 < float(hs["readout"]) < 1.25,
       "%s: Shift: off the grid (x%s, %s)" % (layout, hs and hs["readout"], ns))

print("%d passed, %d failed" % (passed, len(failures)))
sys.exit(1 if failures else 0)
