#!/usr/bin/env python3
# Gridline - no Beta tag on Studio and Tracker, checked in the real app (hidden, isolated config folder and
# HOME, SDL's dummy audio driver, offscreen frames only).
#   1. Each layout's own bar: Studio and Tracker never show the tag, in Dark and Light, at 100 % and 200 %,
#      at 1440x900 and 1280x800, with the menus in the window and in the system's menu bar.
#   2. The layout cards (welcome screen's layout page): Studio and Tracker carry no tag.
#   3. View > Window layout: no "Beta" beside Studio and Tracker.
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


TARGETS = "betabadge"

# ---------------------------------------------------------------- 1. the layouts' own bars
cases = []
for layout in ("studio", "tracker"):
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
    ok("betabadge" not in r, "%s: no Beta tag on %s" % (tag, layout))

# ---------------------------------------------------------------- 2. the layout cards
for theme in ("dark", "light"):
    out, _ = run("cards_" + theme, "studio", ["16 launcher"], theme, extra=["--show", "launcher", "--pane", "launcher-layout"], frames=30, shot=False)
    for i, lid in ((0, "studio"), (1, "tracker")):
        ok(re.search(r"layoutcard %d %s [^\n]* beta=0" % (i, lid), out) is not None, "cards_%s: the %s card has no the Beta tag" % (theme, lid))

# ---------------------------------------------------------------- 3. View > Window layout
out, _ = run("menu", "studio", ["12 quit discard"], extra=["--menu", "layouts"], frames=20, shot=False)
m = re.search(r"MENUDUMP BEGIN layouts\n(.*?)MENUDUMP END", out, re.S)
dump = m.group(1) if m else ""
ok(bool(dump), "menu: the layout menu was dumped")
for name in ("Studio", "Tracker"):
    ln = re.search(name + r"[^\n]*", dump)
    ok(ln is not None and "Beta" not in ln.group(0), "menu: %s is not marked Beta" % name)

print("%d passed, %d failed" % (passed, len(failures)))
if failures:
    for f in failures:
        print("FAIL: " + f)
    sys.exit(1)
