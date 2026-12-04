#!/usr/bin/env python3
# Gridline - the Beta tag of Clips and Smooth (layouts still being finished, ready to try), checked in the
# real app (hidden, isolated config folder and HOME, SDL's dummy audio driver, offscreen frames only).
#   1. Each layout's own bar: Smooth and Clips show the tag (after the menus in the menu row; with the menus
#      in the system's menu bar, in Smooth's control bar or Clips' status bar), Studio and Tracker never.
#      In Dark and Light, at 100 % and 200 %, at 1440x900 and 1280x800: the tag sits inside the window, in
#      its row, clear of the Gridline mark and of Smooth's project title, and its word reads on its face.
#   2. The layout cards (welcome screen's layout page): Clips and Smooth carry the tag, Studio and Tracker not.
#   3. View > Window layout: "Beta" beside Clips and Smooth only.
#   python3 beta_layout_badge_app.py <gridline-app> <song> <out dir>
import json
import os
import re
import shutil
import subprocess
import sys

APP, SONG, OUT = sys.argv[1:4]
failures = []
passed = 0


def ok(cond, msg):
    global passed
    if cond:
        passed += 1
        print("ok - " + msg, flush=True)
    else:
        failures.append(msg)
        print("FAIL: " + msg, flush=True)
    return cond


shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT)


def run(tag, layout, lines, theme="dark", scale=1, size=(1440, 900), frames=50, extra=(), shot=True):
    d = os.path.join(OUT, tag)
    cfg = os.path.join(d, "cfg")
    os.makedirs(os.path.join(cfg, "gridline"))
    os.makedirs(os.path.join(cfg, "home"))
    with open(os.path.join(cfg, "gridline", "settings.json"), "w") as f:
        json.dump({"format": "gridline-settings", "values": {"ui.layoutChosen": True, "ui.layout": layout, "keys.profile": layout,
                                                             "ui.menuStyle": layout}}, f)
    song = os.path.join(d, "song.gridline.json")
    shutil.copyfile(SONG, song)
    shotp = os.path.join(d, "shot.ppm")
    script = os.path.join(d, "input.txt")
    with open(script, "w") as f:
        f.write("\n".join(lines + (["%d shot \"%s\"" % (frames - 8, shotp)] if shot else [])) + "\n")
    env = dict(os.environ, SDL_AUDIODRIVER="dummy", GRIDLINE_NO_PLUGIN_SCAN="1", GRIDLINE_HIDE_PLUGINS="all", GRIDLINE_CONFIG_HOME=cfg,
               HOME=os.path.join(cfg, "home"), GRIDLINE_CRASH_TEST_SENTINEL=os.path.join(d, "sentinel"))
    args = [APP, song, "--hidden", "--no-ui-sounds", "--no-update-check", "--fixed-dt", "16", "--size",
            "%dx%d" % (size[0] * scale, size[1] * scale), "--ui-scale", str(scale), "--dev-input", script, "--frames", str(frames)]
    args += (["--light"] if theme == "light" else []) + list(extra)
    r = subprocess.run(args, env=env, capture_output=True, text=True, timeout=300, stdin=subprocess.DEVNULL)
    with open(os.path.join(d, "run.log"), "w") as f:
        f.write(r.stdout + "\n---- stderr ----\n" + r.stderr)
    ok(r.returncode == 0, "%s: gridline-app ran (%d)" % (tag, r.returncode))
    img = None
    if shot and os.path.exists(shotp):
        with open(shotp, "rb") as f:
            data = f.read()
        m = re.match(rb"P6\s+(\d+)\s+(\d+)\s+(\d+)\s", data)
        if m:
            img = (int(m.group(1)), int(m.group(2)), data[m.end():], scale)
    if shot:
        ok(img is not None, "%s: the frame was saved" % tag)
    return r.stdout, img


def rects(out):
    """The last rectof line: {name: (x0, y0, x1, y1)} in logical px (names not shown are left out)."""
    res = {}
    for ln in out.splitlines():
        if ln.startswith("rectof frame"):
            res = {}
            parts = ln.split(":", 1)[1].split()
            i = 0
            while i < len(parts):
                if i + 1 < len(parts) and parts[i + 1] == "-":
                    i += 2
                    continue
                if i + 4 < len(parts):
                    res[parts[i]] = tuple(float(v) for v in parts[i + 1:i + 5])
                i += 5
    return res


def lum(c):
    def ch(v):
        v /= 255.0
        return v / 12.92 if v <= 0.03928 else ((v + 0.055) / 1.055) ** 2.4
    return 0.2126 * ch(c[0]) + 0.7152 * ch(c[1]) + 0.0722 * ch(c[2])


def contrast(a, b):
    la, lb = lum(a), lum(b)
    return (max(la, lb) + 0.05) / (min(la, lb) + 0.05)


def colours(img, r, inset=2):
    w, h, b, sc = img
    x0, y0, x1, y1 = [int(v * sc) for v in r]
    i = int(inset * sc)
    out = []
    for y in range(y0 + i, y1 - i):
        for x in range(x0 + i, x1 - i):
            if 0 <= x < w and 0 <= y < h:
                o = (y * w + x) * 3
                out.append((b[o], b[o + 1], b[o + 2]))
    return out


def overlap(a, b):
    return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]


TARGETS = "betabadge bar_mark logic_title logic_bar"

# ---------------------------------------------------------------- 1. the layouts' own bars
cases = []
for layout in ("studio", "logic", "live", "tracker"):
    for theme in ("dark", "light"):
        cases.append((layout, theme, 1, (1440, 900), False))
    cases.append((layout, "dark", 2, (1440, 900), False))
    cases.append((layout, "dark", 1, (1280, 800), False))
    cases.append((layout, "dark", 1, (1440, 900), True))   # the menus in the system's menu bar
    cases.append((layout, "light", 1, (1280, 800), True))
for layout, theme, scale, size, sysm in cases:
    tag = "%s_%s_%dx_%dx%d%s" % (layout, theme, scale, size[0], size[1], "_sysmenu" if sysm else "")
    out, img = run(tag, layout, ["36 rectof " + TARGETS], theme, scale, size, extra=["--system-menu"] if sysm else [])
    r = rects(out)
    beta = layout in ("logic", "live")
    if not beta:
        ok("betabadge" not in r, "%s: no Beta tag on %s" % (tag, layout))
        continue
    if not ok("betabadge" in r, "%s: the Beta tag is shown" % tag):
        continue
    b = r["betabadge"]
    ok(abs((b[3] - b[1]) - 16) < 0.6 and 24 <= b[2] - b[0] <= 60, "%s: the tag is 16 px tall and a word wide (%s)" % (tag, b))
    ok(b[0] >= 0 and b[1] >= 0 and b[2] <= size[0] and b[3] <= size[1], "%s: the tag is inside the window" % tag)
    if "bar_mark" in r:
        ok(not overlap(b, r["bar_mark"]), "%s: the tag is clear of the Gridline mark" % tag)
    if "logic_title" in r:
        ok(not overlap(b, r["logic_title"]), "%s: the tag is clear of the project title" % tag)
    # (On Linux the in-window row stays unless the desktop runs a global menu host; the test display
    # has none, so there the system-menu cases check the in-window row like the others.)
    if sysm and sys.platform != "darwin":
        sysm = False
    if sysm and layout == "logic":
        ok("logic_bar" in r and r["logic_bar"][1] <= b[1] and b[3] <= r["logic_bar"][3], "%s: without the menu row the tag is in Smooth's bar" % tag)
    if sysm and layout == "live":
        ok(b[1] >= size[1] - 40, "%s: without the menu row the tag is in Clips' status bar (y %.0f)" % (tag, b[1]))
    if not sysm:
        ok(b[3] <= 40, "%s: the tag is in the menu row (y %.0f..%.0f)" % (tag, b[1], b[3]))
    if img:
        cols = colours(img, b)
        face = max(set(cols), key=cols.count) if cols else (0, 0, 0)
        best = max((contrast(c, face) for c in cols), default=1.0)
        ok(best >= 3.0, "%s: the word reads on the tag's face (best contrast %.2f)" % (tag, best))

# ---------------------------------------------------------------- 2. the layout cards
for theme in ("dark", "light"):
    out, _ = run("cards_" + theme, "studio", ["16 launcher"], theme, extra=["--show", "launcher", "--pane", "launcher-layout"], frames=30, shot=False)
    for i, lid in enumerate(("studio", "live", "logic", "tracker")):
        want = 1 if lid in ("live", "logic") else 0
        ok(re.search(r"layoutcard %d %s [^\n]* beta=%d" % (i, lid, want), out) is not None,
           "cards_%s: the %s card %s the Beta tag" % (theme, lid, "carries" if want else "has no"))

# ---------------------------------------------------------------- 3. View > Window layout
out, _ = run("menu", "studio", ["12 quit discard"], extra=["--menu", "layouts"], frames=20, shot=False)
m = re.search(r"MENUDUMP BEGIN layouts\n(.*?)MENUDUMP END", out, re.S)
dump = m.group(1) if m else ""
ok(bool(dump), "menu: the layout menu was dumped")
for line_re, name in ((r"Clips[^\n]*Beta", "Clips"), (r"Smooth[^\n]*Beta", "Smooth")):
    ok(re.search(line_re, dump) is not None, "menu: %s is marked Beta" % name)
for name in ("Studio", "Tracker"):
    ln = re.search(name + r"[^\n]*", dump)
    ok(ln is not None and "Beta" not in ln.group(0), "menu: %s is not marked Beta" % name)

print("%d passed, %d failed" % (passed, len(failures)))
if failures:
    for f in failures:
        print("FAIL: " + f)
    sys.exit(1)
